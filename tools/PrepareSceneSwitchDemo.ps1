param([switch]$SkipBuild)
$ErrorActionPreference='Stop'
$workspacePath=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$buildPath=Join-Path $workspacePath 'build/sentwin'
$cmakeLine=Select-String -LiteralPath (Join-Path $buildPath 'CMakeCache.txt') -Pattern '^CMAKE_COMMAND:INTERNAL='
if(!$cmakeLine){throw 'Configure build/sentwin before preparing the SceneSwitch demo.'}
$cmakeTool=$cmakeLine.Line.Split('=',2)[1]
if(!$SkipBuild){
    & $cmakeTool --build $buildPath --config Debug --target SenTwinSceneSwitchPackageTests --parallel 6
    if($LASTEXITCODE){throw 'Debug build failed; no package was published.'}
}
& $cmakeTool -E chdir $workspacePath ctest --test-dir $buildPath -C Debug --output-on-failure -R '^SenTwinSceneSwitchPlayerPublicationTests$'
if($LASTEXITCODE){throw 'SceneSwitch formal publication or native/managed regression failed.'}
$package=(Get-Content -LiteralPath (Join-Path $buildPath 'scene-switch-demo-latest.txt') -Raw).Trim()
Write-Output ('Example project: '+(Join-Path $workspacePath 'examples/SceneSwitch/SceneSwitch.project'))
Write-Output ('Published Player: '+(Join-Path $package 'SenTwinPlayer.exe'))
