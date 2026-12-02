param([string]$Destination = (Join-Path $PSScriptRoot '../build/model-measurement-20261019'), [string]$SourceFixture='')
$ErrorActionPreference = 'Stop'
if (Test-Path -LiteralPath $Destination) { throw 'Fixture already exists; choose a new directory.' }
$root = [IO.Path]::GetFullPath($Destination)
$buildRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../build'))+[IO.Path]::DirectorySeparatorChar
if (!$root.StartsWith($buildRoot, [StringComparison]::OrdinalIgnoreCase)) { throw 'Fixture must be under workspace build.' }
New-Item -ItemType Directory -Path $root | Out-Null
function SaveJson($path, $value) {
    New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($path)) | Out-Null
    [IO.File]::WriteAllText($path, ($value | ConvertTo-Json -Depth 100), [Text.UTF8Encoding]::new($false))
}
if($SourceFixture) {
    $original = Get-Content (Join-Path $SourceFixture 'Measurement.project') -Raw | ConvertFrom-Json
    foreach($directory in @('Assets','Library','ProjectSettings')) {
        Copy-Item -LiteralPath (Join-Path $SourceFixture $directory) -Destination $root -Recurse
    }
    $oldUuid = $original.project_uuid
    $original.project_uuid = [guid]::NewGuid().ToString()
    $original.project_name = 'Industrial Model Final Review'
    SaveJson (Join-Path $root 'Measurement.project') $original
    $fixture = Get-Content (Join-Path $SourceFixture 'fixture.json') -Raw | ConvertFrom-Json
    $fixture.project_uuid = $original.project_uuid
    $fixture.note = 'Exact baseline Assets/Artifacts/settings copy; independent project/session. No original user project writes.'
    SaveJson (Join-Path $root 'fixture.json') $fixture
    $session = Get-Content (Join-Path ($SourceFixture+'-userdata') "SenTwin/Editor/Sessions/$oldUuid/EditorSession.json") -Raw | ConvertFrom-Json
    $session.project_uuid = $original.project_uuid
    $session.selected_game_object_uuid = ''
    SaveJson (Join-Path ($root+'-userdata') "SenTwin/Editor/Sessions/$($original.project_uuid)/EditorSession.json") $session
    Get-Item (Join-Path $root 'Measurement.project')
    return
}
$entries = [Collections.Generic.List[object]]::new()
$sources = [Collections.Generic.List[object]]::new()
$models = @(
    @{ Root='D:/pro/Demo'; Source='Assets/models/sx1.fbx'; Name='sx1' },
    @{ Root=(Join-Path $buildRoot 'model-drop-review-20261018'); Source='Assets/Model/AK117.fbx'; Name='small' }
)
$modelIds = @{}
foreach ($model in $models) {
    $source = Join-Path $model.Root $model.Source
    $meta = Get-Content -LiteralPath ($source + '.meta') -Raw | ConvertFrom-Json
    $target = Join-Path $root ('Assets/models/' + [IO.Path]::GetFileName($source))
    New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($target)) | Out-Null
    Copy-Item -LiteralPath $source -Destination $target
    Copy-Item -LiteralPath ($source + '.meta') -Destination ($target + '.meta')
    $registry = Get-Content -LiteralPath (Join-Path $model.Root 'Library/ArtifactRegistry.registry') -Raw | ConvertFrom-Json
    foreach ($entry in $registry.artifacts | Where-Object source_uuid -eq $meta.source_uuid) {
        $entry.source_path = $target.Replace('\','/')
        $entries.Add($entry)
        $artifact = Join-Path $model.Root ('Library/Artifacts/' + $entry.path)
        if (Test-Path -LiteralPath $artifact -PathType Leaf) {
            $output = Join-Path $root ('Library/Artifacts/' + $entry.path)
            New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($output)) | Out-Null
            Copy-Item -LiteralPath $artifact -Destination $output
        }
    }
    foreach ($state in $registry.sources | Where-Object source_uuid -eq $meta.source_uuid) { $sources.Add($state) }
    $modelIds[$model.Name] = $meta.model_artifact_uuid
}
$projectId = [guid]::NewGuid().ToString()
SaveJson (Join-Path $root 'Measurement.project') @{
    format_version=1;project_uuid=$projectId;project_name='Model Measurement';engine_version='0.1.0';
    assets_directory='Assets';library_directory='Library';logs_directory='Logs';temp_directory='Temp';project_settings_directory='ProjectSettings'
}
SaveJson (Join-Path $root 'Library/ArtifactRegistry.registry') @{version=1; artifacts=@($entries.ToArray()); sources=@($sources.ToArray())}
$settings = Get-Content (Join-Path $buildRoot 'model-final-acceptance-20261015/ProjectSettings/ProjectSettings.json') -Raw | ConvertFrom-Json
$settings.default_scene = 'scenes/empty.scene'
SaveJson (Join-Path $root 'ProjectSettings/ProjectSettings.json') $settings
$base = Get-Content 'D:/pro/Demo/Assets/scenes/New Scene.scene' -Raw | ConvertFrom-Json
$lights = @($base.game_objects | Where-Object { @($_.components | Where-Object type -eq 'DirectionalLight').Count -gt 0 })
foreach ($kind in @('empty','small','sx1')) {
    $objects = @($lights)
    if ($kind -ne 'empty') {
        $objects += @{
            id=[guid]::NewGuid().ToString();name=$kind;active=$true;layer=0;parent_id='';sibling_index=$objects.Count
            components=@(@{type='Transform';position=@(0,0,0);rotation=@(0,0,0);scale=@(1,1,1)},
                @{type='Model';model_ref=@{uuid=$modelIds[$kind]}})
        }
    }
    SaveJson (Join-Path $root "Assets/scenes/$kind.scene") @{version=5;game_objects=@($objects)}
}
# Isolate Editor settings/session too; use a known single-tab Scene/Game layout.
$userRoot = $root + '-userdata'
$template = Get-Content (Join-Path $buildRoot 'scene-presentation-user-data-20261019/SenTwin/Editor/Sessions/75c3aa04-f3b8-4878-9d21-45fbe16b7526/EditorSession.json') -Raw | ConvertFrom-Json
$template.project_uuid=$projectId
$template.current_scene='scenes/empty.scene'
$template.recent_scenes=@('scenes/empty.scene')
$template.selected_game_object_uuid=''
$template.hierarchy.expanded_nodes=@(); $template.hierarchy.expanded_objects=@()
SaveJson (Join-Path $userRoot "SenTwin/Editor/Sessions/$projectId/EditorSession.json") $template
SaveJson (Join-Path $root 'fixture.json') @{
    project_uuid=$projectId; models=$modelIds; created=(Get-Date).ToString('o'); source_roots=@($models.Root)
    copied_artifacts=$entries.Count; camera_sx1=@(7,750,2100,0,-0.32); scene_extent=@(1280,720)
    note='Copied source and necessary artifacts only; no original project writes. No Game Camera; single Scene view.'
}
Get-Item -LiteralPath (Join-Path $root 'Measurement.project')
