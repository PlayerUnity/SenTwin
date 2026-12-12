param(
    [Parameter(Mandatory = $true)][string]$Editor,
    [Parameter(Mandatory = $true)][string]$Fixture
)
$ErrorActionPreference = 'Stop'
$fixturePath = (Resolve-Path -LiteralPath $Fixture).Path
$editorPath = (Resolve-Path -LiteralPath $Editor).Path
$variables = @{
    LOCALAPPDATA = ($fixturePath + '-userdata')
    SENTWIN_RESOURCE_ACCEPTANCE = (Join-Path $fixturePath 'ResourceAcceptance.json')
    SENTWIN_RESOURCE_ACCEPTANCE_MODE = 'model-prefab'
    SENTWIN_FRAME_DIAGNOSTICS = '1'
    SENTWIN_PERF_BASELINE = '1'
    SENTWIN_PERF_SCENE = 'Assets/Empty.scene'
    SENTWIN_PERF_CAMERA = '[2,3.8,14,0,0]'
    SENTWIN_PERF_NO_HIZ = '1'
    SENTWIN_PERF_NO_MESHLET = '1'
    SENTWIN_PERF_NO_SHADOW = '1'
    SENTWIN_PERF_EXIT_SECONDS = '85'
}
$previous = @{}
$started = [DateTime]::UtcNow
try {
    foreach ($name in $variables.Keys) {
        $previous[$name] = [Environment]::GetEnvironmentVariable($name, 'Process')
        [Environment]::SetEnvironmentVariable($name, $variables[$name], 'Process')
    }
    $projectFile = Join-Path $fixturePath 'Placement.project'
    $process = Start-Process -FilePath $editorPath -ArgumentList @('--project', ('"' + $projectFile + '"')) `
        -WorkingDirectory $fixturePath -WindowStyle Hidden -PassThru `
        -RedirectStandardOutput (Join-Path $fixturePath 'EditorStdout.log') `
        -RedirectStandardError (Join-Path $fixturePath 'EditorStderr.log')
    $null = $process.Handle
} finally {
    foreach ($name in $previous.Keys) {
        [Environment]::SetEnvironmentVariable($name, $previous[$name], 'Process')
    }
}
if (!$process.WaitForExit(100000)) {
    Stop-Process -Id $process.Id
    throw 'The isolated Release editor did not complete the Vulkan acceptance run.'
}
$process.WaitForExit()
$process.Refresh()
$result = Join-Path $fixturePath 'ModelPrefabPlacementResult.json'
if (!(Test-Path -LiteralPath $result) -or (Get-Item -LiteralPath $result).LastWriteTimeUtc -lt $started) {
    Get-Content -LiteralPath (Join-Path $fixturePath 'EditorStderr.log') -Tail 30
    throw "No fresh Model Prefab render evidence. Editor exit code $($process.ExitCode)."
}
$report = Get-Content -LiteralPath $result -Raw
Write-Output $report
if ($process.ExitCode -ne 0 -or !($report | ConvertFrom-Json).pass) {
    throw 'Model Prefab Vulkan acceptance failed.'
}
