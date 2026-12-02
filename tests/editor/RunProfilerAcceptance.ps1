param(
    [Parameter(Mandatory=$true)][string]$Fixture,
    [ValidateSet('Debug','Release')][string]$Configuration='Release',
    [ValidateSet('off','light','detail','panel')][string]$Mode='light',
    [ValidateSet('full','upload-close','reopen')][string]$Scenario='full',
    [ValidateSet('baseline','mixed','cancel')][string]$AdmissionAudit,
    [switch]$ReuseAdmissionBaseline,
    [Parameter(Mandatory=$true)][string]$RunLabel
)
$ErrorActionPreference='Stop'
$profilerWorkspace=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$profilerBuild=(Resolve-Path (Join-Path $profilerWorkspace 'build/sentwin')).Path
$profilerSource=(Resolve-Path -LiteralPath $Fixture).Path
if(!$profilerSource.StartsWith($profilerBuild+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase) -or
   !(Split-Path $profilerSource -Leaf).StartsWith('resource-acceptance-')){throw 'Only an existing isolated acceptance fixture is allowed.'}
if($RunLabel -notmatch '^[A-Za-z0-9_-]+$'){throw 'Unsafe run label.'}
if($AdmissionAudit -and ($Mode -ne 'detail' -or $Scenario -ne 'full')){throw 'Admission audit requires -Mode detail -Scenario full.'}
$profilerRunParent=if($AdmissionAudit){Join-Path ([IO.Path]::GetTempPath()) 'sentwin-resource-audit'}else{$profilerBuild}
$profilerRoot=Join-Path $profilerRunParent ('resource-acceptance-profiler-'+$RunLabel)
if($ReuseAdmissionBaseline){
    if($AdmissionAudit -ne 'cancel' -or !(Test-Path -LiteralPath (Join-Path $profilerRoot 'profiler-audit-baseline.json')) -or
       (Test-Path -LiteralPath (Join-Path $profilerRoot 'profiler-audit-cancel.json'))){throw 'Only the cancellation run may reuse a completed isolated baseline; each capture is written once.'}
}else{
    if(Test-Path -LiteralPath $profilerRoot){throw 'A new run directory is required; existing evidence is never overwritten.'}
    New-Item -ItemType Directory -Path $profilerRoot -Force | Out-Null
    foreach($profilerItem in @('assets','Library','Acceptance.project','ResourceAcceptance.json')){
        Copy-Item -LiteralPath (Join-Path $profilerSource $profilerItem) -Destination $profilerRoot -Recurse
    }
}
$profilerMarker=Join-Path $profilerRoot 'ResourceAcceptance.json'
$profilerConfig=Get-Content -LiteralPath $profilerMarker -Raw | ConvertFrom-Json
if(!$profilerConfig.allow_scene_mutation -or $profilerConfig.models.Count -ne 4){throw 'Invalid fixture marker.'}
$profilerAuditFiles=@()
if($AdmissionAudit -eq 'mixed'){
    $profilerAuditFiles=@(Get-ChildItem -LiteralPath (Join-Path $profilerRoot 'Library/Artifacts/textures') -File -Filter '*.texture' |
        Sort-Object -Property @{Expression='Length';Descending=$true},Name | Select-Object -First 6)
    if($profilerAuditFiles.Count -ne 6){throw 'Mixed audit requires six registered Texture Artifacts.'}
    $profilerConfig | Add-Member -Force NoteProperty audit_textures @($profilerAuditFiles.BaseName)
    [IO.File]::WriteAllText($profilerMarker,($profilerConfig|ConvertTo-Json -Depth 30))
    Copy-Item -LiteralPath (Join-Path $profilerRoot 'assets/models/pk.fbx') -Destination (Join-Path $profilerRoot 'AuditInput.fbx')
    New-Item -ItemType Directory -Path (Join-Path $profilerRoot 'assets/audit-imported') | Out-Null
}
$profilerProtected=@{}
$profilerRelatives=@('EmptyA.scene','EmptyB.scene')+@($profilerConfig.models | ForEach-Object relative_source)+@($profilerConfig.preview_models)
foreach($profilerRelative in $profilerRelatives){
    $profilerFile=Join-Path $profilerRoot ('assets/'+$profilerRelative)
    $profilerProtected[$profilerFile]=(Get-FileHash -LiteralPath $profilerFile).Hash
    if(Test-Path -LiteralPath ($profilerFile+'.meta')){$profilerProtected[$profilerFile+'.meta']=(Get-FileHash -LiteralPath ($profilerFile+'.meta')).Hash}
}
foreach($profilerFile in $profilerAuditFiles){$profilerProtected[$profilerFile.FullName]=(Get-FileHash -LiteralPath $profilerFile.FullName).Hash}
if($AdmissionAudit -eq 'mixed'){
    $profilerFile=Join-Path $profilerRoot 'AuditInput.fbx'
    $profilerProtected[$profilerFile]=(Get-FileHash -LiteralPath $profilerFile).Hash
}
$profilerExe=Join-Path $profilerBuild "$Configuration/SenTwinEditor.exe"
$profilerLogLabel=if($AdmissionAudit){$AdmissionAudit}else{'full'}
$profilerEnvironment=@{
    LOCALAPPDATA=$(Join-Path $profilerRunParent ('profiler-userdata-'+$RunLabel+$(if($AdmissionAudit){"-$AdmissionAudit"}else{''})))
    SENTWIN_RESOURCE_ACCEPTANCE=$profilerMarker
    SENTWIN_RESOURCE_ACCEPTANCE_MODE=$Scenario
    SENTWIN_RESOURCE_ACCEPTANCE_PREVIEWS=$null
    SENTWIN_RESOURCE_ADMISSION_AUDIT=$(if($AdmissionAudit){$AdmissionAudit}else{$null})
    SENTWIN_PROFILER_ACCEPTANCE=$Mode
    SENTWIN_PERF_BASELINE='1'
    SENTWIN_PERF_SCENE='assets/EmptyA.scene'
    SENTWIN_PERF_CAMERA='[0,2,8,0,-0.15]'
    SENTWIN_PERF_MOTION=$null
    SENTWIN_PERF_EXIT_SECONDS=$null
    SENTWIN_PERF_NO_HIZ=$null
    SENTWIN_PERF_NO_MESHLET=$null
    SENTWIN_PERF_NO_SHADOW=$null
    SENTWIN_PERF_KEEP_EMPTY_CULL=$null
    SENTWIN_PERF_SELECTION=$null
    SENTWIN_FRAME_DIAGNOSTICS=$null
    SENTWIN_FRAME_SAMPLES=$null
    SENTWIN_CPU_CAPTURE=$(if($Mode -eq 'off'){'0'}else{'1'})
    SENTWIN_CPU_CAPTURE_DETAILS=$(if($Mode -in @('detail','panel')){'1'}else{$null})
}
$profilerPrevious=@{}
function Set-ProfilerEnvironment([string]$Name,$Value){
    # PowerShell's string conversion may turn $null into an existing empty
    # variable. getenv() distinguishes that from absence (e.g. stod(""));
    # explicitly remove opt-out switches rather than setting empty strings.
    if($null -eq $Value){Remove-Item -LiteralPath ('Env:'+$Name) -ErrorAction SilentlyContinue}
    else{[Environment]::SetEnvironmentVariable($Name,[string]$Value,'Process')}
}
try{
    foreach($profilerName in $profilerEnvironment.Keys){
        $profilerPrevious[$profilerName]=[Environment]::GetEnvironmentVariable($profilerName,'Process')
        Set-ProfilerEnvironment $profilerName $profilerEnvironment[$profilerName]
    }
    $profilerProcess=Start-Process -FilePath $profilerExe -ArgumentList @('--project',('"'+(Join-Path $profilerRoot 'Acceptance.project')+'"')) `
        -WorkingDirectory $profilerWorkspace -WindowStyle Hidden -PassThru `
        -RedirectStandardOutput (Join-Path $profilerRoot $(if($AdmissionAudit){"$profilerLogLabel.stdout.log"}else{'stdout.log'})) `
        -RedirectStandardError (Join-Path $profilerRoot $(if($AdmissionAudit){"$profilerLogLabel.stderr.log"}else{'stderr.log'}))
    $profilerWatch=[Diagnostics.Stopwatch]::StartNew()
    while(!$profilerProcess.HasExited -and $profilerWatch.Elapsed.TotalMinutes -lt 12){Start-Sleep -Milliseconds 250;$profilerProcess.Refresh()}
    if(!$profilerProcess.HasExited){$profilerProcess.CloseMainWindow() | Out-Null;throw "Acceptance timed out; normal close requested for PID $($profilerProcess.Id)."}
    $profilerProcess.WaitForExit()
    foreach($profilerFile in $profilerProtected.Keys){
        if((Get-FileHash -LiteralPath $profilerFile).Hash -ne $profilerProtected[$profilerFile]){throw "Protected file changed: $profilerFile"}
    }
    $profilerLog=Get-ChildItem -LiteralPath (Join-Path $profilerRoot 'logs') -Filter 'SenTwinEditor-*.log' | Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if(!$profilerLog){throw 'Missing Editor log.'}
    & python -B (Join-Path $PSScriptRoot 'analyze_profiler_acceptance.py') $profilerRoot $(if($AdmissionAudit){"profiler-summary-$AdmissionAudit.json"}else{'profiler-summary.json'})
    if($LASTEXITCODE -ne 0 -or $profilerProcess.ExitCode -ne 0){throw "Acceptance failed; preserve $profilerRoot"}
    Write-Output "ProfilerAcceptance Mode=$Mode Scenario=$Scenario Exit=$($profilerProcess.ExitCode) Seconds=$($profilerWatch.Elapsed.TotalSeconds) Protected=$($profilerProtected.Count) Root=$profilerRoot"
}finally{
    foreach($profilerName in $profilerPrevious.Keys){Set-ProfilerEnvironment $profilerName $profilerPrevious[$profilerName]}
}
