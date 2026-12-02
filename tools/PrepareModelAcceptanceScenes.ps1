param([Parameter(Mandatory=$true)][string]$Fixture)
$ErrorActionPreference='Stop'
$root=[IO.Path]::GetFullPath($Fixture)
$buildRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../build'))+[IO.Path]::DirectorySeparatorChar
if(!$root.StartsWith($buildRoot,[StringComparison]::OrdinalIgnoreCase)){throw 'Independent build fixture required'}
function SaveNewJson($path,$value) {
    if(Test-Path -LiteralPath $path){throw "Refusing to replace $path"}
    [IO.File]::WriteAllText($path,($value|ConvertTo-Json -Depth 100),[Text.UTF8Encoding]::new($false))
}
$original=Get-Content (Join-Path $root 'Assets/scenes/sx1.scene') -Raw
$shared=$original|ConvertFrom-Json
$model=@($shared.game_objects|Where-Object { @($_.components|Where-Object type -eq 'Model').Count -gt 0 })[0]
$second=$model|ConvertTo-Json -Depth 100|ConvertFrom-Json
$second.id=[guid]::NewGuid().ToString();$second.name='sx1 shared instance';$second.sibling_index=2
($second.components|Where-Object type -eq 'Transform').position=@(200,0,0)
$shared.game_objects=@($shared.game_objects)+@($second)
SaveNewJson (Join-Path $root 'Assets/scenes/sx1-shared.scene') $shared
$player=$original|ConvertFrom-Json
$camera=@{id=[guid]::NewGuid().ToString();name='Acceptance Camera';active=$true;layer=0;parent_id='';sibling_index=2;
    components=@(@{type='Transform';position=@(7,750,2100);rotation=@(-0.32,0,0);scale=@(1,1,1)},
        @{type='Camera';field_of_view_degrees=45.0;near_plane=0.1;far_plane=100000.0})}
$player.game_objects=@($player.game_objects)+@($camera)
SaveNewJson (Join-Path $root 'Assets/scenes/player-sx1.scene') $player
SaveNewJson (Join-Path $root 'Assets/scenes/player-sx1.scene.meta') @{version=1;assetType='Scene';uuid=[guid]::NewGuid().ToString()}
Write-Output 'Added shared-instance and Player-camera scenes; original baseline scenes unchanged.'
