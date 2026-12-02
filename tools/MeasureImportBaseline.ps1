param([string]$Fixture=(Join-Path $PSScriptRoot '../build/model-measurement-20261019'),[int]$Runs=3,
    [string]$Executable=(Join-Path $PSScriptRoot '../build/sentwin/Release/SenTwinModelArtifactTests.exe'), [switch]$ProfileOnly)
$ErrorActionPreference='Stop'
if(Get-Process cl,SenTwinEditor -ErrorAction SilentlyContinue){throw 'Stop compilation and Editor measurement before import sampling.'}
$label=if($ProfileOnly){'Release-import-profile-'}else{'Release-import-'}
$out=Join-Path $Fixture ('Measurements/'+$label+(Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $out | Out-Null
$exe=[IO.Path]::GetFullPath($Executable)
$source=Join-Path $Fixture 'Assets/models/sx1.fbx'
$results=[Collections.Generic.List[object]]::new()
for($i=1;$i -le [Math]::Min($Runs,3);$i++) {
    $stdout=Join-Path $out "run-$i.log"
    $previousProfile=$env:SENTWIN_IMPORT_PROFILE_ATTRIBUTES
    try {
        $env:SENTWIN_IMPORT_PROFILE_ATTRIBUTES='1'
        $mode=if($ProfileOnly){'--profile-import'}else{'--import-service'}
        $p=Start-Process -FilePath $exe -ArgumentList @($mode,('"'+$source+'"')) -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdout -RedirectStandardError (Join-Path $out "run-$i-errors.log")
    } finally {$env:SENTWIN_IMPORT_PROFILE_ATTRIBUTES=$previousProfile}
    $watch=[Diagnostics.Stopwatch]::StartNew()
    $peakPrivate=0L;$peakWorking=0L
    while(!$p.HasExited) {
        Start-Sleep -Milliseconds 100;$p.Refresh()
        if(!$p.HasExited){$peakPrivate=[Math]::Max($peakPrivate,$p.PrivateMemorySize64);$peakWorking=[Math]::Max($peakWorking,$p.PeakWorkingSet64)}
        if($watch.Elapsed.TotalMinutes -gt 20){throw 'Import exceeded 20 minutes; process not force-closed.'}
    }
    $line=Get-Content -LiteralPath $stdout | Where-Object {$_ -like 'IMPORT_TIMING *'} | Select-Object -Last 1
    $stats=@{}
    foreach($m in [regex]::Matches([string]$line,'([A-Za-z_]+)=([0-9.eE+-]+)')){$stats[$m.Groups[1].Value]=[double]::Parse($m.Groups[2].Value,[Globalization.CultureInfo]::InvariantCulture)}
    if($stats.Count -lt 4){throw 'Import timing parser did not obtain the required phases; preserve raw stdout for analysis.'}
    $signature=Get-Content -LiteralPath $stdout | Where-Object {$_ -like 'IMPORT_OUTPUT *'} | Select-Object -Last 1
    $results.Add(@{run=$i;exit_code=$p.ExitCode;wall_seconds=$watch.Elapsed.TotalSeconds;timings=$stats;output_signature=$signature;peak_private_mib=$peakPrivate/1MB;peak_working_set_mib=$peakWorking/1MB})
    [IO.File]::WriteAllText((Join-Path $out 'imports.json'),(@{exe=$exe;exe_sha256=(Get-FileHash $exe).Hash;source_sha256=(Get-FileHash $source).Hash;profile_only=[bool]$ProfileOnly;runs=@($results.ToArray());note='Same copied sx1 and default settings; fresh temporary project each run. Profile-only excludes Artifact transaction. Per-vertex attribute profiling enabled in both builds; OS file cache not flushed. Working-set peak polled every 100ms. Not Editor UI acceptance.'}|ConvertTo-Json -Depth 8))
    Write-Output "Import run $i exit=$($p.ExitCode) wall=$($watch.Elapsed.TotalSeconds) $line"
    if($p.ExitCode -ne 0 -or !$line){throw 'Import run failed or omitted timings; do not accept it.'}
}
Write-Output $out
