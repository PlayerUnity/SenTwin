param(
    [Parameter(Mandatory=$true)][string]$ProjectRoot,
    [ValidateSet('Debug','Release')][string]$Configuration='Release',
    [string]$RunLabel='run1'
)
$ErrorActionPreference='Stop'
$previewWorkspace=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$previewBuild=(Resolve-Path (Join-Path $previewWorkspace 'build')).Path
$previewRoot=(Resolve-Path -LiteralPath $ProjectRoot).Path
if(!$previewRoot.StartsWith($previewBuild+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase) -or
   !(Split-Path $previewRoot -Leaf).StartsWith('resource-acceptance-')) {throw 'Refusing a non-isolated Project'}
$previewMarker=Join-Path $previewRoot 'ResourceAcceptance.json'
$previewConfig=Get-Content -LiteralPath $previewMarker -Raw | ConvertFrom-Json
if(!$previewConfig.allow_scene_mutation -or $previewConfig.preview_models.Count -lt 2){throw 'Missing preview acceptance marker'}
if($RunLabel -notmatch '^[A-Za-z0-9_-]+$'){throw 'Invalid run label'}
$previewExe=Join-Path $previewWorkspace "build/sentwin/$Configuration/SenTwinEditor.exe"
if(!(Test-Path -LiteralPath $previewExe)){throw 'Build SenTwinEditor first'}
$previewProtected=@{}
$previewProtectedPaths=@('EmptyA.scene','EmptyB.scene')+@($previewConfig.models | ForEach-Object relative_source)+@($previewConfig.preview_models)
foreach($previewRelative in $previewProtectedPaths) {
    $previewFile=Join-Path $previewRoot ('assets/'+$previewRelative)
    $previewProtected[$previewFile]=(Get-FileHash -LiteralPath $previewFile).Hash
    if(Test-Path -LiteralPath ($previewFile+'.meta')){$previewProtected[$previewFile+'.meta']=(Get-FileHash -LiteralPath ($previewFile+'.meta')).Hash}
}
$previewEnvironment=@{
    LOCALAPPDATA=(Join-Path (Split-Path $previewRoot -Parent) ('preview-userdata-'+(Split-Path $previewRoot -Leaf)))
    SENTWIN_RESOURCE_ACCEPTANCE=$previewMarker
    SENTWIN_RESOURCE_ACCEPTANCE_MODE='preview-final'
    SENTWIN_RESOURCE_ACCEPTANCE_PREVIEWS=$null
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
    SENTWIN_FRAME_DIAGNOSTICS='1'
    SENTWIN_FRAME_SAMPLES='1'
}
$previewPrevious=@{}
try {
    foreach($previewName in $previewEnvironment.Keys) {
        $previewPrevious[$previewName]=[Environment]::GetEnvironmentVariable($previewName,'Process')
        if($null -eq $previewEnvironment[$previewName]) {Remove-Item -LiteralPath ('Env:'+$previewName) -ErrorAction SilentlyContinue}
        else {[Environment]::SetEnvironmentVariable($previewName,$previewEnvironment[$previewName],'Process')}
    }
    $previewBefore=Get-Date
    & $previewExe --project (Join-Path $previewRoot 'Acceptance.project') *> (Join-Path $previewRoot "console-$Configuration-$RunLabel.log")
    $previewExit=$LASTEXITCODE
    $previewLog=Get-ChildItem (Join-Path $previewRoot 'logs') -Filter 'SenTwinEditor-*.log' |
        Where-Object LastWriteTime -GE $previewBefore | Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if(!$previewLog){throw 'No new Editor trace log'}
    foreach($previewFile in $previewProtected.Keys) {
        if((Get-FileHash -LiteralPath $previewFile).Hash -ne $previewProtected[$previewFile]){throw "Protected Scene/source/meta changed: $previewFile"}
    }
    Write-Output "ProtectedFileHashesUnchanged=$($previewProtected.Count)"
    Write-Output "EditorExit=$previewExit Trace=$($previewLog.FullName)"
    & python (Join-Path $PSScriptRoot 'analyze_resource_acceptance.py') $previewLog.FullName > (Join-Path $previewRoot "summary-$Configuration-$RunLabel.json")
    if($LASTEXITCODE -ne 0 -or $previewExit -ne 0){throw 'Acceptance failed; preserve trace and summary'}
} finally {
    foreach($previewName in $previewPrevious.Keys) {
        if($null -eq $previewPrevious[$previewName]) {Remove-Item -LiteralPath ('Env:'+$previewName) -ErrorAction SilentlyContinue}
        else {[Environment]::SetEnvironmentVariable($previewName,$previewPrevious[$previewName],'Process')}
    }
}
