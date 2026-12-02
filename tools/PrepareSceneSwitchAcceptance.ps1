param([switch]$SkipBuild,[switch]$ScriptedProbeOnly,[switch]$NormalOnly,[string]$OutputParent)
$ErrorActionPreference='Stop'
if($ScriptedProbeOnly -and $NormalOnly){throw 'Select only one acceptance variant.'}
$workspacePath=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$buildPath=Join-Path $workspacePath 'build/sentwin'
$cache=Join-Path $buildPath 'CMakeCache.txt'
$cmakeTool=(Select-String -LiteralPath $cache -Pattern '^CMAKE_COMMAND:INTERNAL=').Line.Split('=',2)[1]
$dotnetTool=(Select-String -LiteralPath $cache -Pattern '^SENTWIN_DOTNET_EXECUTABLE:FILEPATH=').Line.Split('=',2)[1]
if(!$SkipBuild){
    & $cmakeTool --build $buildPath --config Debug --target SenTwinSceneSwitchPackageTests SenTwinEditor --parallel 6
    if($LASTEXITCODE){throw 'SenTwin acceptance Debug build failed.'}
}
$acceptanceParent=if($OutputParent){(Resolve-Path -LiteralPath $OutputParent).Path}else{Join-Path $workspacePath 'build'}
if(!(Test-Path -LiteralPath $acceptanceParent -PathType Container)){throw 'The acceptance output parent must be an existing directory.'}
$acceptanceRoot=Join-Path $acceptanceParent ('sf-'+[Guid]::NewGuid().ToString('N').Substring(0,8))
New-Item -ItemType Directory -Path $acceptanceRoot | Out-Null
$compiler=Join-Path $workspacePath 'tools/SenTwin.ScriptCompiler/bin/Debug/net10.0/SenTwin.ScriptCompiler.dll'
$core=Join-Path $workspacePath 'managed/SenTwin.ScriptCore/bin/Debug/net10.0/SenTwin.ScriptCore.dll'
$validator=Join-Path $buildPath 'Debug/SenTwinSceneSwitchPackageTests.exe'
$variants=if($ScriptedProbeOnly){@('Probe')}elseif($NormalOnly){@('Normal')}else{@('Normal','Fault')}
foreach($variant in $variants){
    $projectRoot=Join-Path $acceptanceRoot ($variant+'Project')
    New-Item -ItemType Directory -Path $projectRoot | Out-Null
    foreach($item in @('Assets','ProjectSettings','SceneSwitch.project')){
        Copy-Item -LiteralPath (Join-Path $workspacePath ('examples/SceneSwitch/'+$item)) -Destination $projectRoot -Recurse
    }
    if($variant -eq 'Fault'){
        $faultSource=Join-Path $projectRoot 'Assets/Scripts/CommitFaultProbe.cs'
        @'
using System;
using System.IO;
using SenTwin.ScriptCore;
[ScriptTypeId("acceptance.scene-switch.commit-fault")]
public sealed class CommitFaultProbe : SenTwinBehaviour {
    public override void OnDisable() {
        var manifest=Environment.GetEnvironmentVariable("SENTWIN_SCENE_FAULT_MANIFEST");
        if(!string.IsNullOrEmpty(manifest)) {
            File.Move(manifest,manifest+".disabled");
            Debug.Log("scene-final.fault:manifest-retired-after-A-exit");
        }
    }
}
'@ | Set-Content -LiteralPath $faultSource -Encoding utf8
        @{version=1;assetType='CSharpScript';uuid='8f21d3a0-7000-4000-8000-00000000c002'} |
            ConvertTo-Json | Set-Content -LiteralPath ($faultSource+'.meta') -Encoding utf8
        $scenePath=Join-Path $projectRoot 'Assets/Scenes/A.scene'
        $scene=Get-Content -LiteralPath $scenePath -Raw | ConvertFrom-Json
        $controller=$scene.game_objects | Where-Object name -eq 'Scene Switch Controller'
        $controller.components+=@{type='Script';enabled=$true;script_asset_uuid='8f21d3a0-7000-4000-8000-00000000c002';script_type_id='acceptance.scene-switch.commit-fault';serialized_properties=@()}
        $scene | ConvertTo-Json -Depth 64 | Set-Content -LiteralPath $scenePath -Encoding utf8
    }
    if($variant -eq 'Probe'){
        $probeUuid='8f21d3a0-7000-4000-8000-00000000c003'
        $probeSource=Join-Path $projectRoot 'Assets/Scripts/SceneSwitchWindowProbe.cs'
        Copy-Item -LiteralPath (Join-Path $workspacePath 'tests/build/fixtures/SceneSwitchWindowProbe.cs') -Destination $probeSource
        @{version=1;assetType='CSharpScript';uuid=$probeUuid} | ConvertTo-Json |
            Set-Content -LiteralPath ($probeSource+'.meta') -Encoding utf8
        foreach($name in @('A','B')){
            $scenePath=Join-Path $projectRoot ("Assets/Scenes/$name.scene")
            $scene=Get-Content -LiteralPath $scenePath -Raw | ConvertFrom-Json
            $controller=$scene.game_objects | Where-Object name -eq 'Scene Switch Controller'
            $controller.components+=@{type='Script';enabled=$true;script_asset_uuid=$probeUuid;script_type_id='acceptance.scene-switch.window-probe';serialized_properties=@()}
            $scene | ConvertTo-Json -Depth 64 | Set-Content -LiteralPath $scenePath -Encoding utf8
        }
    }
    $sources=@(Get-ChildItem -LiteralPath (Join-Path $projectRoot 'Assets/Scripts') -Filter '*.cs' -File | ForEach-Object {
        $meta=Get-Content -LiteralPath ($_.FullName+'.meta') -Raw | ConvertFrom-Json
        @{assetUuid=$meta.uuid;path=$_.FullName}
    })
    $request=@{projectUuid='8f21d3a0-7000-4000-8000-000000009001';projectRoot=$projectRoot;sources=$sources;
        scriptCoreAssemblyPath=$core;outputDirectory=(Join-Path $projectRoot 'Library/ScriptAssemblies');requestGeneration=1;buildConfiguration='Debug'}
    $requestPath=Join-Path $acceptanceRoot ($variant+'-compile.json')
    $request | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $requestPath -Encoding utf8
    & $dotnetTool $compiler $requestPath 2>&1 | Tee-Object (Join-Path $acceptanceRoot ($variant+'-compiler.txt'))
    if($LASTEXITCODE){throw ($variant+' project compilation failed.')}
    $package=Join-Path $acceptanceRoot ($variant+'Player')
    & $validator $workspacePath (Join-Path $projectRoot 'SceneSwitch.project') $package --publish-only 2>&1 |
        Tee-Object (Join-Path $acceptanceRoot ($variant+'-publication.txt'))
    if($LASTEXITCODE){throw ($variant+' formal publication failed.')}
    & $cmakeTool "-DPLAYER_PACKAGE_DIR=$package" -P (Join-Path $workspacePath 'cmake/VerifyPlayerPackage.cmake') 2>&1 |
        Tee-Object (Join-Path $acceptanceRoot ($variant+'-package-verification.txt'))
    if($LASTEXITCODE){throw ($variant+' package integrity verification failed.')}
}
# Resolve and constrain both directory moves before hiding the isolated authors
# and their Library caches. User projects and the example source are untouched.
$offlineRoot=Join-Path $acceptanceRoot 'AuthorsOffline'
New-Item -ItemType Directory -Path $offlineRoot | Out-Null
foreach($variant in $variants){
    $source=[IO.Path]::GetFullPath((Join-Path $acceptanceRoot ($variant+'Project')))
    $destination=[IO.Path]::GetFullPath((Join-Path $offlineRoot ($variant+'Project')))
    foreach($candidate in @($source,$destination)){
        if(!$candidate.StartsWith($acceptanceRoot+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){
            throw 'Isolated author path escaped the acceptance root.'
        }
    }
    Move-Item -LiteralPath $source -Destination $destination
}
New-Item -ItemType Directory -Path (Join-Path $acceptanceRoot 'Evidence') | Out-Null
Write-Output ('Final acceptance root: '+$acceptanceRoot)
if($ScriptedProbeOnly){
    Set-Content -LiteralPath (Join-Path $buildPath 'scene-final-probe-latest.txt') -Value $acceptanceRoot -Encoding utf8
    Write-Output ('Scripted acceptance Player: '+(Join-Path $acceptanceRoot 'ProbePlayer/SenTwinPlayer.exe'))
}else{
    Set-Content -LiteralPath (Join-Path $buildPath 'scene-final-acceptance-latest.txt') -Value $acceptanceRoot -Encoding utf8
    Write-Output ('User acceptance Player: '+(Join-Path $acceptanceRoot 'NormalPlayer/SenTwinPlayer.exe'))
    if(!$NormalOnly){Write-Output 'FaultPlayer is a disposable post-exit fault probe and is not the user acceptance package.'}
}
