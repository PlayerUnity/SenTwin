param([Parameter(Mandatory=$true)][string]$Fixture,[ValidateRange(3,60)][int]$Seconds=12)
# Only generated acceptance fixtures. Never rename a user's Assets/Library.
$ErrorActionPreference='Stop'
$fixturePath=(Resolve-Path -LiteralPath $Fixture).Path
$workspaceBuild=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../build')).Path
if((Split-Path $fixturePath -Parent) -ne $workspaceBuild -or !(Split-Path $fixturePath -Leaf).StartsWith('local-shadow-acceptance-')) {
    throw 'Expected a generated local-shadow-acceptance-* directory directly under this workspace build directory.'
}
$projectPath=(Resolve-Path -LiteralPath (Join-Path $fixturePath 'Project')).Path
$license=Get-Content -LiteralPath (Join-Path $projectPath 'SHADOW-FIXTURE-LICENSE.txt') -Raw
if($license -notmatch 'Generated checker and mathematical fixture geometry'){throw 'Owned fixture provenance is missing.'}
$moves=@()
try {
    foreach($name in @('Assets','Library')) {
        $source=(Resolve-Path -LiteralPath (Join-Path $projectPath $name)).Path
        $destination=Join-Path $projectPath ($name+'.offline')
        if((Split-Path $source -Parent) -ne $projectPath -or (Test-Path -LiteralPath $destination)){throw 'Unsafe or occupied offline fixture path.'}
        Move-Item -LiteralPath $source -Destination $destination
        $moves+=@{Source=$source;Destination=$destination}
    }
    Write-Output 'Generated author Assets and Library are offline for this run; no user project was changed.'
    & (Join-Path $PSScriptRoot 'TestLocalLightPlayer.ps1') -Package (Join-Path $fixturePath 'Player') -Seconds $Seconds
} finally {
    for($i=$moves.Count-1;$i -ge 0;$i--) {
        if(Test-Path -LiteralPath $moves[$i].Source){throw 'Cannot restore fixture without overwriting an existing path.'}
        Move-Item -LiteralPath $moves[$i].Destination -Destination $moves[$i].Source
    }
    Write-Output 'Generated author Assets and Library restored; no source assets deleted.'
}
