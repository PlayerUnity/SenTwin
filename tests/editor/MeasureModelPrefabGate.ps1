param(
    [Parameter(Mandatory = $true)][string]$Editor,
    [Parameter(Mandatory = $true)][string]$SmallProject,
    [Parameter(Mandatory = $true)][string]$ComplexProject,
    [Parameter(Mandatory = $true)][string]$Output,
    [ValidateSet('Legacy', 'Generated', 'Both')][string]$PathKind = 'Both',
    [ValidateSet('All', 'Small', 'Repeated', 'Complex')][string]$Case = 'All',
    [switch]$EvaluateOnly
)
$ErrorActionPreference = 'Stop'
$Editor = (Resolve-Path -LiteralPath $Editor).Path
$SmallProject = (Resolve-Path -LiteralPath $SmallProject).Path
$ComplexProject = (Resolve-Path -LiteralPath $ComplexProject).Path
New-Item -ItemType Directory -Path $Output -Force | Out-Null
$Output = (Resolve-Path -LiteralPath $Output).Path
$samples = @(
    @{ name = 'Small'; project = $SmallProject; count = 1; camera = '[2,3.8,14,0,0]'; timeout = 80 },
    @{ name = 'Repeated'; project = $SmallProject; count = 64; camera = '[15,24,34,0,-0.45]'; timeout = 100 },
    @{ name = 'Complex'; project = $ComplexProject; count = 1; camera = '[7,750,2100,0,-0.32]'; timeout = 270 }
)
$budget = @{
    policy = 'Gate comparison budget for identical geometry and camera'
    first_complete_ms = 'Legacy x 1.20 or Legacy + 500 ms, whichever is greater'
    steady_p95_ms = 'Legacy x 1.20 or Legacy + 2 ms, whichever is greater'
    steady_long_frames = 'Compare count over 50 ms per 1000 sampled frames'
    steady_dedicated_geometry = 'Shared uploads and no extra draws for identical visible geometry'
    scene_document_limit_bytes = 67108864
}
$budget | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $Output 'Budget.json') -Encoding utf8

function Measure-Frames($allFrames, [long]$steady, [long]$last) {
    $ready = @($allFrames | Where-Object { $_.Id -ge $steady -and $_.Id -lt $last -and ($_.Flags -band 3) -eq 0 })
    $hostMs = @($ready | ForEach-Object HostMs | Sort-Object)
    if (!$hostMs.Count) { return @{ samples = 0 } }
    $longFrames = @($hostMs | Where-Object { $_ -gt 50 }).Count
    return @{
        samples = $hostMs.Count
        p50_ms = $hostMs[[Math]::Ceiling(.5 * $hostMs.Count) - 1]
        p95_ms = $hostMs[[Math]::Ceiling(.95 * $hostMs.Count) - 1]
        max_ms = $hostMs[-1]
        frames_over_50ms = $longFrames
        frames_over_50ms_per_1000 = 1000 * $longFrames / $hostMs.Count
        peak_steady_commit_ms = ($ready | Measure-Object CommitMs -Maximum).Maximum
    }
}

function Test-Comparison($sample) {
    $name = $sample.name
    $legacyFolder = Join-Path $Output "$name-Legacy"
    $generatedFolder = Join-Path $Output "$name-Generated"
    $legacyResult = Join-Path $legacyFolder 'Result.json'
    $generatedResult = Join-Path $generatedFolder 'Result.json'
    $issues = [Collections.Generic.List[string]]::new()
    if (!(Test-Path -LiteralPath $legacyResult) -or !(Test-Path -LiteralPath $generatedResult)) {
        $issues.Add('Comparison result missing.')
        return @{ sample = $name; passed = $false; issues = $issues.ToArray() }
    }
    $legacy = Get-Content -LiteralPath $legacyResult -Raw | ConvertFrom-Json
    $generated = Get-Content -LiteralPath $generatedResult -Raw | ConvertFrom-Json
    if ($legacy.exit_code -ne 0 -or $generated.exit_code -ne 0) {
        $issues.Add('Complete runs are unavailable for both paths.')
        return @{ sample = $name; passed = $false; issues = $issues.ToArray() }
    }
    $oldSettings = Get-Content -LiteralPath (Join-Path $legacyFolder 'Conditions.json') -Raw | ConvertFrom-Json
    $newSettings = Get-Content -LiteralPath (Join-Path $generatedFolder 'Conditions.json') -Raw | ConvertFrom-Json
    if ($oldSettings.editor_sha256 -ne $newSettings.editor_sha256 -or $oldSettings.project -ne $newSettings.project -or
        $oldSettings.camera -ne $newSettings.camera -or ($oldSettings.extent -join ',') -ne ($newSettings.extent -join ',') -or
        $oldSettings.vsync -ne $newSettings.vsync) {
        $issues.Add('Binary or render conditions differ.')
    }
    foreach ($pass in 0, 1) {
        $before = $legacy.measurements[$pass]
        $after = $generated.measurements[$pass]
        if (!$before.first -or !$after.first -or !$before.steady -or !$after.steady -or
            !$before.frame_times.samples -or !$after.frame_times.samples) {
            $issues.Add("Presentation or steady samples are missing for pass $pass.")
            continue
        }
        if ($after.first.fromSceneLoadMs -gt [Math]::Max(1.2 * $before.first.fromSceneLoadMs, $before.first.fromSceneLoadMs + 500)) {
            $issues.Add("First complete presentation exceeds the budget for pass $pass.")
        }
        if ($after.frame_times.p95_ms -gt [Math]::Max(1.2 * $before.frame_times.p95_ms, $before.frame_times.p95_ms + 2)) {
            $issues.Add("Host frame P95 exceeds the budget for pass $pass.")
        }
        if ($after.steady.meshUploads -ne $before.steady.meshUploads -or
            $after.steady.drawCalls -gt $before.steady.drawCalls -or
            $after.steady.indexedDrawInstances -ne $before.steady.indexedDrawInstances -or
            $after.first.indexedDrawInstances -ne $before.first.indexedDrawInstances) {
            $issues.Add("Geometry sharing or draw parity failed for pass $pass.")
        }
    }
    $savedScene = Join-Path (Split-Path -Parent $sample.project) $newSettings.scene
    if ((Get-Item -LiteralPath $savedScene).Length -gt $budget.scene_document_limit_bytes) {
        $issues.Add('Generated Scene exceeds the package dependency read limit.')
    }
    return @{ sample = $name; passed = $issues.Count -eq 0; issues = $issues.ToArray() }
}

$paths = if ($EvaluateOnly) { @() } elseif ($PathKind -eq 'Both') { 'Legacy', 'Generated' } else { $PathKind }
foreach ($kind in $paths) {
    foreach ($sample in $samples | Where-Object { $Case -eq 'All' -or $_.name -eq $Case }) {
        if (Get-Process -Name cl,SenTwinEditor,SenTwinPlayer -ErrorAction SilentlyContinue) {
            throw 'An editor, player or compiler is active. Keep measurement processes isolated.'
        }
        $directory = Join-Path $Output ($sample.name + '-' + $kind)
        New-Item -ItemType Directory -Path $directory | Out-Null
        $projectRoot = Split-Path -Parent $sample.project
        $scene = "Assets/Gate$kind-$($sample.count).scene"
        if (!(Test-Path -LiteralPath (Join-Path $projectRoot $scene))) {
            @{ path = $kind; sample = $sample.name; status = 'Comparison Scene unavailable'; scene = $scene } |
                ConvertTo-Json | Set-Content -LiteralPath (Join-Path $directory 'Result.json') -Encoding utf8
            Write-Output "No comparison Scene at $projectRoot/$scene"
            continue
        }
        $variables = @{
            LOCALAPPDATA = (Join-Path $directory 'UserData')
            SENTWIN_PERF_BASELINE = '1'
            SENTWIN_PERF_SCENE = $scene
            SENTWIN_PERF_CAMERA = $sample.camera
            SENTWIN_PERF_EXIT_SECONDS = '9'
            SENTWIN_PERF_WARM_REOPEN = '1'
            SENTWIN_FRAME_DIAGNOSTICS = '1'
            SENTWIN_FRAME_SAMPLES = '1'
            SENTWIN_VULKAN_VALIDATION = $null
            SENTWIN_PERF_NO_HIZ = $null
            SENTWIN_PERF_NO_MESHLET = $null
            SENTWIN_PERF_NO_SHADOW = $null
            SENTWIN_PERF_MOTION = $null
            SENTWIN_DISABLE_BUDGET_CACHE = $null
        }
        $conditions = @{
            editor_sha256 = (Get-FileHash -LiteralPath $Editor).Hash
            project = $sample.project
            scene = $scene
            extent = @(1280, 720)
            camera = $sample.camera
            vsync = 'Common project defaults and driver'
            cold = 'New Editor process and renderer cache. OS file cache not flushed'
            warm = 'Reopen the same Scene within the same Editor process'
        }
        $conditions | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $directory 'Conditions.json') -Encoding utf8
        $previous = @{}
        try {
            foreach ($name in $variables.Keys) {
                $previous[$name] = [Environment]::GetEnvironmentVariable($name, 'Process')
                [Environment]::SetEnvironmentVariable($name, $variables[$name], 'Process')
            }
            $launch = @{
                FilePath = $Editor
                ArgumentList = @('--project', ('"' + $sample.project + '"'))
                WorkingDirectory = $projectRoot
                WindowStyle = 'Hidden'
                PassThru = $true
                RedirectStandardOutput = (Join-Path $directory 'stdout.log')
                RedirectStandardError = (Join-Path $directory 'stderr.log')
            }
            $process = Start-Process @launch
            $null = $process.Handle
        } finally {
            foreach ($name in $previous.Keys) {
                [Environment]::SetEnvironmentVariable($name, $previous[$name], 'Process')
            }
        }
        $watch = [Diagnostics.Stopwatch]::StartNew()
        $peakWorkingSet = 0L
        while (!$process.HasExited -and $watch.Elapsed.TotalSeconds -lt $sample.timeout) {
            $process.Refresh()
            try { $peakWorkingSet = [Math]::Max($peakWorkingSet, $process.PeakWorkingSet64) } catch {}
            Start-Sleep -Milliseconds 500
        }
        if (!$process.HasExited) {
            if (!$process.CloseMainWindow() -or !$process.WaitForExit(8000)) {
                if (!$process.HasExited) { Stop-Process -Id $process.Id }
            }
        }
        $process.WaitForExit()
        $process.Refresh()
        $trace = Get-ChildItem -LiteralPath (Join-Path $projectRoot 'Logs') -Filter 'SenTwinEditor*.log' |
            Sort-Object LastWriteTime -Descending | Select-Object -First 1
        $frames = @{}
        $observations = @()
        if ($trace) {
            $tracePath = Join-Path $directory 'Trace.log'
            Copy-Item -LiteralPath $trace.FullName -Destination $tracePath
            $columns = @()
            foreach ($line in [IO.File]::ReadLines($tracePath)) {
                if ($line -match 'FRAME_SAMPLE_SCHEMA (.+)$') { $columns = $Matches[1].Split(',') }
                elseif ($columns.Count -and $line -match 'FRAME_SAMPLE Id=(\d+) Context=(\d+) Flags=(\d+) Values=(.+)$') {
                    $id = [long]$Matches[1]
                    $flags = [int]$Matches[3]
                    $values = $Matches[4].Split(',')
                    $commit = [double]$values[[Array]::IndexOf($columns, 'AssetCommit')] +
                        [double]$values[[Array]::IndexOf($columns, 'UploadMaintenance')]
                    $frames[$id] = [PSCustomObject]@{ Id = $id; Flags = $flags; HostMs = [double]$values[0]; CommitMs = $commit }
                } elseif ($line -match 'SENTWIN_PERF_JSON (.+)$') {
                    $observations += ($Matches[1] | ConvertFrom-Json)
                }
            }
        }
        $measurement = foreach ($pass in 0, 1) {
            $first = $observations | Where-Object { $_.event -eq 'FirstCompleteModelPresentation' -and $_.pass -eq $pass } |
                Select-Object -First 1
            $steady = $observations | Where-Object { $_.event -eq 'SteadyModelPresentation' -and $_.pass -eq $pass } |
                Select-Object -First 1
            $reopen = $observations | Where-Object { $_.event -eq 'ModelMeasurementReopen' } | Select-Object -First 1
            $end = if ($pass -eq 0 -and $reopen) { $reopen.frame } else { [long]::MaxValue }
            $passStart = if ($pass -eq 1 -and $reopen) { $reopen.frame - 1 } else { 0 }
            $commit = if ($first) {
                ($frames.Values | Where-Object { $_.Id -gt $passStart -and $_.Id -le $first.frame } |
                    Measure-Object CommitMs -Maximum).Maximum
            } else { $null }
            @{
                pass = $(if ($pass -eq 0) { 'cold' } else { 'warm' })
                first = $first
                steady = $steady
                peak_loading_commit_ms = $commit
                frame_times = $(if ($first -and $steady) { Measure-Frames $frames.Values $steady.frame $end })
            }
        }
        @{
            path = $kind
            sample = $sample.name
            exit_code = $process.ExitCode
            process_peak_working_set_bytes = $peakWorkingSet
            measurements = $measurement
        } | ConvertTo-Json -Depth 9 | Set-Content -LiteralPath (Join-Path $directory 'Result.json') -Encoding utf8
        Write-Output "Model Prefab performance evidence $directory"
    }
}

if ($EvaluateOnly -or $PathKind -eq 'Both') {
    $checks = @($samples | Where-Object { $Case -eq 'All' -or $_.name -eq $Case } |
        ForEach-Object { Test-Comparison $_ })
    $passed = ($checks | Where-Object { !$_.passed } | Measure-Object).Count -eq 0
    @{ passed = $passed; results = $checks } | ConvertTo-Json -Depth 5 |
        Set-Content -LiteralPath (Join-Path $Output 'GateResult.json') -Encoding utf8
    if (!$passed) { exit 1 }
}
