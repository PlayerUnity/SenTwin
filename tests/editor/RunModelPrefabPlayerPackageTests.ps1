param(
    [Parameter(Mandatory = $true)][string]$Builder,
    [Parameter(Mandatory = $true)][string]$PlayerDirectory,
    [Parameter(Mandatory = $true)][string]$Project,
    [switch]$Variants,
    [switch]$Nested
)
$ErrorActionPreference = 'Stop'
$run = Join-Path ([IO.Path]::GetTempPath()) ("sentwin-prefab-" + [Guid]::NewGuid().ToString('N').Substring(0, 10))
$package = Join-Path $run 'Player'
$cwd = Join-Path $run 'WorkingDirectory'
$report = Join-Path $run 'PlayerDiagnostics.jsonl'
New-Item -ItemType Directory -Path $cwd | Out-Null
$buildArgument = if ($Nested) { '--model-prefab-nested-package' }
    elseif ($Variants) { '--model-prefab-variant-package' } else { '--model-prefab-package' }
& $Builder $buildArgument $Project $PlayerDirectory $package
if ($LASTEXITCODE -ne 0) { throw "Generated Model Prefab package build failed. Evidence directory $run" }

$forbidden = Get-ChildItem -LiteralPath $package -File -Recurse | Where-Object {
    $_.Extension -in '.fbx', '.obj', '.gltf', '.glb', '.mesh' -or
    $_.Name -match 'assimp|meshoptimizer|SenTwinEditor|SenTwinHub'
}
if ($forbidden) { throw ($forbidden.FullName -join [Environment]::NewLine) }
$variables = @{
    SENTWIN_SCENE_DIAGNOSTICS = $report
    SENTWIN_VULKAN_VALIDATION = '1'
}
$previous = @{}
try {
    foreach ($name in $variables.Keys) {
        $previous[$name] = [Environment]::GetEnvironmentVariable($name, 'Process')
        [Environment]::SetEnvironmentVariable($name, $variables[$name], 'Process')
    }
    $launch = @{
        FilePath = (Join-Path $package 'SenTwinPlayer.exe')
        WorkingDirectory = $cwd
        WindowStyle = 'Hidden'
        PassThru = $true
        RedirectStandardOutput = (Join-Path $run 'stdout.log')
        RedirectStandardError = (Join-Path $run 'stderr.log')
    }
    $process = Start-Process @launch
    $null = $process.Handle
} finally {
    foreach ($name in $previous.Keys) {
        [Environment]::SetEnvironmentVariable($name, $previous[$name], 'Process')
    }
}
$deadline = [DateTime]::UtcNow.AddSeconds(45)
$ready = $null
while (!$process.HasExited -and [DateTime]::UtcNow -lt $deadline) {
    if (Test-Path -LiteralPath $report) {
        $records = Get-Content -LiteralPath $report | ForEach-Object { try { $_ | ConvertFrom-Json } catch {} }
        $ready = $records | Where-Object {
            $_.identity_consistent -and $_.presented_scope -eq $_.render_scope -and
            $_.resources.instance_owners -eq 4 -and $_.resources.mesh_uploads -gt 0 -and
            $_.resources.asset_jobs -eq 0 -and $_.resources.model_plans -eq 0
        } | Select-Object -Last 1
        if ($ready) { break }
    }
    Start-Sleep -Milliseconds 200
    $process.Refresh()
}
if (!$process.HasExited) {
    if (!$process.CloseMainWindow() -or !$process.WaitForExit(10000)) {
        if (!$process.HasExited) { Stop-Process -Id $process.Id }
        throw "Standalone Player could not close normally. Evidence directory $run"
    }
}
$process.WaitForExit()
$process.Refresh()
Write-Output "Standalone Player evidence $run"
if ($process.ExitCode -ne 0 -or !$ready) {
    Get-Content -LiteralPath (Join-Path $run 'stderr.log') -Tail 25
    throw 'Standalone Player did not present the complete generated Scene.'
}
$closed = Get-Content -LiteralPath $report -Tail 1 | ConvertFrom-Json
$uploads = $closed.resource_peaks.mesh_uploads
if ($Nested -and $uploads -ne 4) {
    throw "Nested instances did not share the four streamed geometry buffers. Observed uploads $uploads."
}
$draws = Select-String -LiteralPath (Join-Path $run 'stdout.log') -Pattern 'Player render summary:.*ModelDrawCalls=[1-9]'
if (!$draws -or $closed.type -ne 'closed' -or $closed.validation_errors -ne 0 -or $closed.admission_outstanding -ne 0) {
    throw 'Player draw or close invariants failed.'
}
$ready | ConvertTo-Json -Depth 6
$closed | ConvertTo-Json -Depth 6
if (!$closed.validation_enabled) {
    Write-Output 'Player rendered and closed. Vulkan Validation could not be enabled.'
    exit 77
}
