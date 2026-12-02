param([Parameter(Mandatory)][string]$AcceptanceRoot,[switch]$FaultAfterExit,[switch]$ScriptedProbe,
    [ValidateRange(3,60)][int]$NormalSmokeSeconds)
$ErrorActionPreference='Stop'
$AcceptanceRoot=[IO.Path]::GetFullPath($AcceptanceRoot)
if($FaultAfterExit -and $ScriptedProbe){throw 'Use one isolated acceptance variant at a time.'}
if($NormalSmokeSeconds -and ($FaultAfterExit -or $ScriptedProbe)){throw 'NormalSmokeSeconds is only for the healthy NormalPlayer.'}
$variant=if($ScriptedProbe){'Probe'}elseif($FaultAfterExit){'Fault'}else{'Normal'}
$package=Join-Path $AcceptanceRoot ($variant+'Player')
$evidence=Join-Path $AcceptanceRoot 'Evidence'
if($NormalSmokeSeconds -or $ScriptedProbe){
    $author=Join-Path $AcceptanceRoot ($variant+'Project')
    $offlineAuthor=Join-Path $AcceptanceRoot ('AuthorsOffline/'+$variant+'Project')
    if((Test-Path -LiteralPath $author) -or !(Test-Path -LiteralPath (Join-Path $offlineAuthor 'Library') -PathType Container)){
        throw 'The generated author project and its Library must be offline.'
    }
}
$outsideCwd=Join-Path ([IO.Path]::GetTempPath()) ('SenTwinSceneCwd-'+[Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $outsideCwd | Out-Null
function Get-PackageFingerprint([string]$Root){
    @(Get-ChildItem -LiteralPath $Root -Recurse -Force -File | Sort-Object FullName | ForEach-Object {
        [ordered]@{path=[IO.Path]::GetRelativePath($Root,$_.FullName);bytes=$_.Length;modified_utc_ticks=$_.LastWriteTimeUtc.Ticks;
            sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash}
    })
}
$before=Get-PackageFingerprint $package
$before | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $evidence ($variant+'-files-before.json')) -Encoding utf8
$stdout=Join-Path $evidence ($variant+'-stdout.txt')
$stderr=Join-Path $evidence ($variant+'-stderr.txt')
$probeEvidence=Join-Path $evidence 'Probe-actions.txt'
if($ScriptedProbe -and (Test-Path -LiteralPath $probeEvidence)){throw 'Use a freshly published Probe fixture.'}
$savedCapture=$env:SENTWIN_CPU_CAPTURE;$savedExport=$env:SENTWIN_CPU_CAPTURE_EXPORT
$savedDiagnostics=$env:SENTWIN_SCENE_DIAGNOSTICS;$savedFault=$env:SENTWIN_SCENE_FAULT_MANIFEST
$savedProbe=$env:SENTWIN_SCENE_WINDOW_PROBE_STEP
$savedProbeEvidence=$env:SENTWIN_SCENE_WINDOW_PROBE_EVIDENCE
try {
    $env:SENTWIN_CPU_CAPTURE='1'
    $env:SENTWIN_CPU_CAPTURE_EXPORT=Join-Path $evidence ($variant+'-profile.json')
    $env:SENTWIN_SCENE_DIAGNOSTICS=Join-Path $evidence ($variant+'-diagnostics.jsonl')
    $env:SENTWIN_SCENE_FAULT_MANIFEST=if($FaultAfterExit){Join-Path $package 'Data/Managed/ScriptManifest.json'}else{$null}
    $env:SENTWIN_SCENE_WINDOW_PROBE_STEP=if($ScriptedProbe){'0'}else{$null}
    $env:SENTWIN_SCENE_WINDOW_PROBE_EVIDENCE=if($ScriptedProbe){$probeEvidence}else{$null}
    # A visible GLFW window is intentional for this requested standalone-window
    # verification. This launches no UI automation or shell inside an app.
    $playerProcess=Start-Process -FilePath (Join-Path $package 'SenTwinPlayer.exe') -WorkingDirectory $outsideCwd -WindowStyle Normal -PassThru `
        -RedirectStandardOutput $stdout -RedirectStandardError $stderr
} finally {
    $env:SENTWIN_CPU_CAPTURE=$savedCapture;$env:SENTWIN_CPU_CAPTURE_EXPORT=$savedExport
    $env:SENTWIN_SCENE_DIAGNOSTICS=$savedDiagnostics;$env:SENTWIN_SCENE_FAULT_MANIFEST=$savedFault
    $env:SENTWIN_SCENE_WINDOW_PROBE_STEP=$savedProbe
    $env:SENTWIN_SCENE_WINDOW_PROBE_EVIDENCE=$savedProbeEvidence
}
$playerProcess.Id | Set-Content -LiteralPath (Join-Path $evidence ($variant+'-pid.txt'))
$started=[DateTime]::UtcNow
$samples=[Collections.Generic.List[object]]::new()
$probeDone=$false;$closeSent=$false;$closeSentAt=$null
while(!$playerProcess.HasExited -and $samples.Count -lt 600){
    $playerProcess.Refresh()
    if($closeSentAt -and !$playerProcess.HasExited -and ([DateTime]::UtcNow-$closeSentAt).TotalSeconds -ge 20){
        throw 'Player did not exit after a normal close; no forced termination.'
    }
    if(($ScriptedProbe -or $NormalSmokeSeconds) -and !$closeSent -and !$playerProcess.HasExited){
        $elapsed=([DateTime]::UtcNow-$started).TotalSeconds
        if($ScriptedProbe){
            $probeDone=(Test-Path -LiteralPath $probeEvidence) -and
                [bool](Select-String -LiteralPath $probeEvidence -SimpleMatch 'scene-probe.done:6' -Quiet)
        }
        # Process lifecycle only: normal close of the executable launched here.
        # The scripted test never drives Windows input. Wait for the profiler
        # export if possible without stalling any scene request or rendering.
        $shouldClose=if($NormalSmokeSeconds){$elapsed -ge $NormalSmokeSeconds}else{
            ($probeDone -and (Test-Path -LiteralPath (Join-Path $evidence 'Probe-profile.json'))) -or $elapsed -ge 45
        }
        if($shouldClose){
            if($playerProcess.Path -ne (Join-Path $package 'SenTwinPlayer.exe') -or !$playerProcess.CloseMainWindow()){
                throw 'Acceptance Player did not accept a normal close; no forced termination.'
            }
            $closeSent=$true
            $closeSentAt=[DateTime]::UtcNow
        }
    }
    $dedicated=$null;$shared=$null
    $counters=Get-Counter "\GPU Process Memory(pid_$($playerProcess.Id)_*)\Dedicated Usage",`
        "\GPU Process Memory(pid_$($playerProcess.Id)_*)\Shared Usage" -MaxSamples 1 -ErrorAction SilentlyContinue
    $valid=@($counters.CounterSamples | Where-Object { $_.Status -eq 0 -and $_.CookedValue -ge 0 })
    $dedicatedValues=@($valid | Where-Object Path -like '*\dedicated usage')
    $sharedValues=@($valid | Where-Object Path -like '*\shared usage')
    if($dedicatedValues.Count){$dedicated=[uint64](($dedicatedValues | Measure-Object CookedValue -Sum).Sum)}
    if($sharedValues.Count){$shared=[uint64](($sharedValues | Measure-Object CookedValue -Sum).Sum)}
    if(!$playerProcess.HasExited){
        $playerProcess.Refresh()
        $samples.Add([ordered]@{elapsed_ms=([DateTime]::UtcNow-$started).TotalMilliseconds;working_set_bytes=$playerProcess.WorkingSet64;
            private_bytes=$playerProcess.PrivateMemorySize64;process_peak_working_set_bytes=$playerProcess.PeakWorkingSet64;
            dedicated_gpu_counter_bytes=$dedicated;shared_gpu_counter_bytes=$shared})
    }
    Start-Sleep -Milliseconds 250
}
if(!$playerProcess.HasExited){throw 'Window verification exceeded the bounded sampling session; Player remains available for normal close.'}
$playerProcess.WaitForExit()
$after=Get-PackageFingerprint $package
$after | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $evidence ($variant+'-files-after.json')) -Encoding utf8
$readonly=($before | ConvertTo-Json -Depth 5 -Compress) -ceq ($after | ConvertTo-Json -Depth 5 -Compress)
$samples | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $evidence ($variant+'-os-memory.json')) -Encoding utf8
$summary=[ordered]@{variant=$variant;pid=$playerProcess.Id;exit_code=$playerProcess.ExitCode;working_directory=$outsideCwd;
    package=$package;package_readonly=$readonly;files_before=$before.Count;files_after=$after.Count;memory_samples=$samples.Count;
    dedicated_gpu_measurement='Windows GPU Process Memory counters, sampled across adapters; not an exact Vulkan allocation total';
    user_manual_verification='pending'}
$summary | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $evidence ($variant+'-process-summary.json')) -Encoding utf8
if(!$FaultAfterExit -and (!$readonly -or $playerProcess.ExitCode -ne 0)){throw 'Healthy standalone Player failed read-only/normal-close verification.'}
if($NormalSmokeSeconds -or $ScriptedProbe){
    $rows=Get-Content -LiteralPath (Join-Path $evidence ($variant+'-diagnostics.jsonl')) | ForEach-Object {$_ | ConvertFrom-Json}
    $closed=@($rows | Where-Object type -eq 'closed')
    if(!$closeSent -or $closed.Count -ne 1 -or !$closed[0].validation_enabled -or
        $closed[0].validation_errors -ne 0 -or @($rows | Where-Object type -eq 'scene_ready').Count -eq 0){
        throw 'Expected a presented Scene and normal Validation-clean shutdown.'
    }
}
if($ScriptedProbe){
    $output=Get-Content -LiteralPath $stdout -Raw
    $actions=if(Test-Path -LiteralPath $probeEvidence){Get-Content -LiteralPath $probeEvidence -Raw}else{''}
    $render=[regex]::Match($output,'Player render summary: Frames=(\d+) ModelDrawCalls=(\d+)')
    $hasGeometry=$render.Success -and [long]$render.Groups[2].Value -ge [long]$render.Groups[1].Value
    if(!$probeDone -or $actions -notmatch 'scene-probe.invalid-target:retained-A' -or
        $actions -notmatch 'scene-probe.malformed-target:retained-A' -or
        $actions -notmatch 'scene-probe.cancelled:retained-A' -or $actions -match 'scene-probe.failure:' -or
        !$hasGeometry -or ([regex]::Matches($output,'SCENE_SWITCH_FIRST_FRAME Request=')).Count -ne 6 -or
        $output -match 'Validation Error|VUID-' -or (Get-Content -LiteralPath $stderr -Raw) -match 'Validation Error|VUID-'){
        throw 'Scripted standalone Player did not complete all six valid presents and failure/cancel checks.'
    }
}
if($FaultAfterExit -and ($playerProcess.ExitCode -eq 0 -or (Get-Content -LiteralPath $stderr -Raw) -notlike '*Published Script Assembly/Manifest missing*')){
    throw 'Post-exit fault did not follow the declared fatal report/exit strategy.'
}
$summary | ConvertTo-Json -Depth 5
