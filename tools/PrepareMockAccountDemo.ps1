param([string]$OutputDirectory = '', [switch]$SkipBuild)
$ErrorActionPreference='Stop'
$workspacePath=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$demoPath=Join-Path $workspacePath 'examples/MockAccount'
$buildPath=Join-Path $workspacePath 'build/sentwin'
$cmakeLine=Select-String -LiteralPath (Join-Path $buildPath 'CMakeCache.txt') -Pattern '^CMAKE_COMMAND:INTERNAL='
if(!$cmakeLine){throw 'Configure build/sentwin before preparing this demo.'}
$cmakeTool=$cmakeLine.Line.Split('=',2)[1]
$dotnetLine=Select-String -LiteralPath (Join-Path $buildPath 'CMakeCache.txt') -Pattern '^SENTWIN_DOTNET_EXECUTABLE:FILEPATH='
if(!$dotnetLine){throw 'The configured .NET executable is missing.'}
$dotnetTool=$dotnetLine.Line.Split('=',2)[1]
if(!$SkipBuild){
    & $cmakeTool --build $buildPath --config Debug --target SenTwinEditor SenTwinMockAccountPackageTests --parallel 6
    if($LASTEXITCODE){throw 'Debug build failed; package was not attempted.'}
}
$assemblyPath=Join-Path $demoPath 'Library/ScriptAssemblies'
$manifestPath=Join-Path $assemblyPath 'ScriptManifest.json'
$generation=1
if(Test-Path -LiteralPath $manifestPath){$generation=[uint64](Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json).generation+1}
$sources=@('MockAccountFlow.cs','MockAccountPage.cs') | ForEach-Object {
    $source=Join-Path $demoPath ('Assets/Scripts/'+$_)
    $meta=Get-Content -LiteralPath ($source+'.meta') -Raw | ConvertFrom-Json
    @{assetUuid=$meta.uuid;path=$source}
}
$request=@{projectUuid='77b80895-fd95-4dc2-9526-cbf03dc18501';projectRoot=$demoPath;sources=@($sources);
    scriptCoreAssemblyPath=(Join-Path $workspacePath 'managed/SenTwin.ScriptCore/bin/Debug/net10.0/SenTwin.ScriptCore.dll');
    outputDirectory=$assemblyPath;requestGeneration=$generation;buildConfiguration='Debug';previousManifestPath=$manifestPath}
$request | ConvertTo-Json -Depth 8 | & $dotnetTool (Join-Path $workspacePath 'tools/SenTwin.ScriptCompiler/bin/Debug/net10.0/SenTwin.ScriptCompiler.dll') -
if($LASTEXITCODE){throw 'Demo script compilation failed.'}
if(!$OutputDirectory){$OutputDirectory=Join-Path $workspacePath ('build/demo-'+(Get-Date -Format 'yyyyMMdd-HHmmss'))}
$OutputDirectory=[IO.Path]::GetFullPath($OutputDirectory)
if(Test-Path -LiteralPath $OutputDirectory){throw 'Output exists. Choose a new directory; no files were removed.'}
$validator=Join-Path $buildPath 'Debug/SenTwinMockAccountPackageTests.exe'
& $validator $workspacePath (Join-Path $demoPath 'MockAccount.project') $OutputDirectory
if($LASTEXITCODE){throw 'Demo package or native/managed validation failed. See the reported evidence.'}
Write-Output ('Editor project: '+(Join-Path $demoPath 'MockAccount.project'))
Write-Output ('Player: '+(Join-Path $OutputDirectory 'SenTwinPlayer.exe'))
