param(
    [Parameter(Mandatory=$true)][string]$Package,
    [ValidateRange(3,60)][int]$Seconds=12,
    [ValidateSet('none','light','detail')][string]$Profiler='none'
)
# Explicit acceptance process only. Does not touch an existing Editor/Player,
# installed data, or user Scene. Uses normal WM_CLOSE, never force-terminates.
# Use a freshly generated acceptance package: Player resolves the Windows known
# LocalAppData folder (not the LOCALAPPDATA environment variable) and writes
# normal logs below SenTwinPlayer/<generated-project-uuid>. These are retained.
$ErrorActionPreference='Stop'
$packagePath=[IO.Path]::GetFullPath($Package)
$exePath=Join-Path $packagePath 'SenTwinPlayer.exe'
if(!(Test-Path -LiteralPath $exePath -PathType Leaf)){throw 'Packaged SenTwinPlayer.exe is missing.'}
if(!(Test-Path -LiteralPath (Join-Path $packagePath 'PlayerManifest.json'))){throw 'PlayerManifest.json is missing.'}
$evidencePath=Join-Path (Split-Path $packagePath -Parent) ('player-smoke-'+(Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $evidencePath | Out-Null
function Get-PackageHashes {
    $result=@{}
    Get-ChildItem -LiteralPath $packagePath -Recurse -File | ForEach-Object {
        $result[$_.FullName]=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash
    }
    return $result
}
$before=Get-PackageHashes
$profilerVariables=@{SENTWIN_CPU_CAPTURE='0';SENTWIN_CPU_CAPTURE_DETAILS=$null;SENTWIN_CPU_CAPTURE_EXPORT=$null}
if($Profiler -ne 'none'){
    if($Seconds -lt 25){throw 'Profiler observation needs at least 25s including renderer startup and the one-shot capture.'}
    $profilerVariables=@{SENTWIN_CPU_CAPTURE='1';SENTWIN_CPU_CAPTURE_DETAILS=$(if($Profiler -eq 'detail'){'1'}else{$null});
        SENTWIN_CPU_CAPTURE_EXPORT=(Join-Path $evidencePath 'profiler-capture.json')}
}
$profilerPrevious=@{}
try{
    foreach($profilerName in $profilerVariables.Keys){
        $profilerPrevious[$profilerName]=[Environment]::GetEnvironmentVariable($profilerName,'Process')
        if($null -eq $profilerVariables[$profilerName]){Remove-Item -LiteralPath ('Env:'+$profilerName) -ErrorAction SilentlyContinue}
        else{[Environment]::SetEnvironmentVariable($profilerName,$profilerVariables[$profilerName],'Process')}
    }
    $process=Start-Process -FilePath $exePath -WorkingDirectory $evidencePath -PassThru -WindowStyle Hidden `
        -RedirectStandardOutput (Join-Path $evidencePath 'stdout.log') -RedirectStandardError (Join-Path $evidencePath 'stderr.log')
}finally{
    foreach($profilerName in $profilerPrevious.Keys){
        if($null -eq $profilerPrevious[$profilerName]){Remove-Item -LiteralPath ('Env:'+$profilerName) -ErrorAction SilentlyContinue}
        else{[Environment]::SetEnvironmentVariable($profilerName,$profilerPrevious[$profilerName],'Process')}
    }
}
$watch=[Diagnostics.Stopwatch]::StartNew()
while(!$process.HasExited -and $watch.Elapsed.TotalSeconds -lt $Seconds){Start-Sleep -Milliseconds 250;$process.Refresh()}
if($process.HasExited){throw "Player exited before the observation window; evidence=$evidencePath"}
if($process.Path -ne $exePath){throw 'Unexpected process identity; no close sent.'}
if(!$process.CloseMainWindow()){throw "Player did not accept normal window close; inspect PID $($process.Id); evidence=$evidencePath"}
if(!$process.WaitForExit(20000)){throw "Player did not finish shutdown; inspect PID $($process.Id); no forced termination performed."}
$process.WaitForExit()
if($process.ExitCode -ne 0){throw "Player failed with exit $($process.ExitCode); evidence=$evidencePath"}
$after=Get-PackageHashes
if($before.Count -ne $after.Count){throw 'Player changed packaged file count.'}
foreach($key in $before.Keys){if($before[$key] -ne $after[$key]){throw "Player changed a packaged file: $key"}}
$stderr=Get-Content -LiteralPath (Join-Path $evidencePath 'stderr.log') -Raw
if($stderr -match 'VUID-|Validation Error'){throw "Vulkan Validation failure; evidence=$evidencePath"}
$stdout=Get-Content -LiteralPath (Join-Path $evidencePath 'stdout.log') -Raw
if($stdout -notmatch 'Initializing standalone Vulkan Scene renderer'){throw 'Did not enter the real standalone Scene renderer.'}
$trace=[regex]::Match($stdout,'Full trace log file: ([^\r\n]+)')
if($trace.Success -and (Test-Path -LiteralPath $trace.Groups[1].Value)) {
    Copy-Item -LiteralPath $trace.Groups[1].Value -Destination (Join-Path $evidencePath 'player-trace.log')
}
Write-Output "Player standalone window smoke passed: observed ${Seconds}s, normal close, exit0, package SHA256 unchanged; evidence=$evidencePath"
Write-Output 'This is a process/render-lifecycle smoke, not manual visual acceptance or a performance sample.'
if($Profiler -ne 'none'){
    if($stdout -notmatch 'Player profiler capture saved:'){throw "Player capture did not complete; evidence=$evidencePath"}
    & python -B (Join-Path $PSScriptRoot '../tests/editor/analyze_player_profiler.py') (Join-Path $evidencePath 'profiler-capture.json')
    if($LASTEXITCODE -ne 0){throw "Player capture analysis failed; evidence=$evidencePath"}
    Write-Output 'The separate bounded recorder snapshot is a diagnostic sample; Debug is not a Release performance baseline.'
}
