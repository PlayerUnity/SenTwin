param(
    [ValidateSet('empty','small','sx1','sx1-moving','sx1-shared')][string]$Group='empty',
    [ValidateSet('Debug','Release')][string]$Configuration='Release',
    [string]$Fixture=(Join-Path $PSScriptRoot '../build/model-measurement-20261019'),
    [string]$Executable='',
    [int]$Seconds=215,
    [switch]$DisableBudgetCache,
    [switch]$NoHiZ, [switch]$NoMeshlet, [switch]$NoShadow, [switch]$Selection,
    [string]$Camera='', [switch]$KeepEmptyCull
)
$ErrorActionPreference='Stop'
if (Get-Process cl -ErrorAction SilentlyContinue) { throw 'Compiler active. Do not measure during compilation.' }
if (Get-Process SenTwinEditor -ErrorAction SilentlyContinue) { throw 'Editor already running. Do not overlap measurement sessions.' }
$exe=if($Executable){[IO.Path]::GetFullPath($Executable)}else{Join-Path $PSScriptRoot "../build/sentwin/$Configuration/SenTwinEditor.exe"}
$out=Join-Path $Fixture ("Measurements/$Configuration-$Group-"+(Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $out -Force | Out-Null
$variables=@('LOCALAPPDATA','SENTWIN_PERF_BASELINE','SENTWIN_PERF_SCENE','SENTWIN_FRAME_DIAGNOSTICS','SENTWIN_FRAME_SAMPLES','SENTWIN_PERF_CAMERA','SENTWIN_PERF_MOTION','SENTWIN_PERF_EXIT_SECONDS','SENTWIN_DISABLE_BUDGET_CACHE','SENTWIN_PERF_NO_HIZ','SENTWIN_PERF_NO_MESHLET','SENTWIN_PERF_NO_SHADOW','SENTWIN_PERF_SELECTION','SENTWIN_PERF_KEEP_EMPTY_CULL')
$previous=@{}
foreach($key in $variables){$previous[$key]=[Environment]::GetEnvironmentVariable($key,'Process')}
try {
    $env:LOCALAPPDATA=$Fixture + '-userdata'
    $env:SENTWIN_PERF_BASELINE='1';$env:SENTWIN_FRAME_DIAGNOSTICS='1';$env:SENTWIN_FRAME_SAMPLES='1'
    $env:SENTWIN_DISABLE_BUDGET_CACHE=if($DisableBudgetCache){'1'}else{$null}
    $env:SENTWIN_PERF_NO_HIZ=if($NoHiZ){'1'}else{$null}
    $env:SENTWIN_PERF_NO_MESHLET=if($NoMeshlet){'1'}else{$null}
    $env:SENTWIN_PERF_NO_SHADOW=if($NoShadow){'1'}else{$null}
    $env:SENTWIN_PERF_SELECTION=if($Selection){'1'}else{$null}
    $env:SENTWIN_PERF_KEEP_EMPTY_CULL=if($KeepEmptyCull){'1'}else{$null}
    $scene=if($Group -eq 'sx1-moving'){'sx1'}else{$Group}
    $env:SENTWIN_PERF_SCENE="Assets/scenes/$scene.scene"
    $env:SENTWIN_PERF_CAMERA=if($scene -eq 'small'){'[0,2,8,0,-0.15]'}else{'[7,750,2100,0,-0.32]'}
    if($Camera){$parsed=ConvertFrom-Json $Camera;if($parsed.Count -ne 5){throw 'Camera requires [x,y,z,yaw,pitch]'};$env:SENTWIN_PERF_CAMERA=$Camera}
    $env:SENTWIN_PERF_MOTION=if($Group -eq 'sx1-moving'){'1'}else{$null}
    $env:SENTWIN_PERF_EXIT_SECONDS=[string]$Seconds
    $hardware=@{
        group=$Group;configuration=$Configuration;exe=$exe;exe_sha256=(Get-FileHash $exe).Hash;budget_cache_disabled=[bool]$DisableBudgetCache
        gpu_experiment=@{no_hiz=[bool]$NoHiZ;no_meshlet=[bool]$NoMeshlet;no_shadow=[bool]$NoShadow;selection=[bool]$Selection;keep_empty_cull=[bool]$KeepEmptyCull}
        camera=$env:SENTWIN_PERF_CAMERA;scene=$env:SENTWIN_PERF_SCENE;extent=@(1280,720);single_view='Scene'
        cpu=(Get-CimInstance Win32_Processor | Select-Object Name,NumberOfCores,NumberOfLogicalProcessors)
        gpu=(Get-CimInstance Win32_VideoController | Select-Object Name,DriverVersion)
        background=(Get-Process Unity,UnityHub,chrome,crossfire -ErrorAction SilentlyContinue | Select-Object ProcessName,Id)
        start=(Get-Date).ToString('o');measurement_seconds=$Seconds;poll_seconds=1
    }
    [IO.File]::WriteAllText((Join-Path $out 'conditions.json'),($hardware|ConvertTo-Json -Depth 10))
    $editor=Start-Process -FilePath $exe -ArgumentList @('--project',('"'+(Join-Path $Fixture 'Measurement.project')+'"')) -WorkingDirectory $Fixture -PassThru -WindowStyle Normal -RedirectStandardOutput (Join-Path $out 'stdout.log') -RedirectStandardError (Join-Path $out 'stderr.log')
} finally { foreach($key in $variables){[Environment]::SetEnvironmentVariable($key,$previous[$key],'Process')} }
$samples=[Collections.Generic.List[object]]::new()
$watch=[Diagnostics.Stopwatch]::StartNew()
$lastCpu=0.0;$lastTime=0.0;$poll=0
$boardVram=$null;$processVram=$null
while(!$editor.HasExited) {
    Start-Sleep -Seconds 1
    $editor.Refresh()
    if($editor.HasExited){break}
    $t=$watch.Elapsed.TotalSeconds
    $cpu=$editor.TotalProcessorTime.TotalSeconds
    if(($poll++ % 5) -eq 0) {
        try {
            $board= & nvidia-smi --query-gpu=memory.used --format=csv,noheader,nounits 2>$null
            $boardVram=if($LASTEXITCODE -eq 0){[double]($board|Select-Object -First 1)}else{$null}
            $memory=Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUProcessMemory -ErrorAction Stop | Where-Object Name -like "pid_$($editor.Id)_*"
            $processVram=if($memory){[double](($memory|Measure-Object DedicatedUsage -Sum).Sum)/1MB}else{$null}
        } catch {$processVram=$null}
    }
    $samples.Add(@{seconds=$t;cpu_percent=100*($cpu-$lastCpu)/[Environment]::ProcessorCount/($t-$lastTime);working_set_mib=$editor.WorkingSet64/1MB;peak_working_set_mib=$editor.PeakWorkingSet64/1MB;private_mib=$editor.PrivateMemorySize64/1MB;process_vram_mib=$processVram;board_vram_mib=$boardVram})
    $lastCpu=$cpu;$lastTime=$t
    if($samples.Count -ge 1200){break}
}
$exit=if($editor.HasExited){$editor.ExitCode}else{$null}
[IO.File]::WriteAllText((Join-Path $out 'resources.json'),(@{exit_code=$exit;samples=@($samples.ToArray());elapsed_seconds=$watch.Elapsed.TotalSeconds}|ConvertTo-Json -Depth 5))
$trace=Get-ChildItem (Join-Path $Fixture 'Logs') -Filter '*.log' | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if($trace){Copy-Item -LiteralPath $trace.FullName -Destination (Join-Path $out 'trace.log')}
Write-Output $out
if(!$editor.HasExited){throw 'Measurement timed out; Editor was not force-closed. Inspect it before continuing.'}
if($exit -ne 0){throw "Editor exited with $exit. This run is not accepted."}
