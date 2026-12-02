param(
    [Parameter(Mandatory=$true)][string]$Executable,
    [Parameter(Mandatory=$true)][string]$Artifact,
    [Parameter(Mandatory=$true)][string]$Output,
    [int]$Runs=3
)
$ErrorActionPreference='Stop'
if(Get-Process cl,SenTwinEditor -ErrorAction SilentlyContinue){throw 'Do not measure during compilation or Editor use.'}
$exePath=[IO.Path]::GetFullPath($Executable)
$artifactPath=[IO.Path]::GetFullPath($Artifact)
$outputPath=[IO.Path]::GetFullPath($Output)
New-Item -ItemType Directory -Path $outputPath -Force | Out-Null
$results=@()
for($run=1;$run -le $Runs;$run++) {
    $stdout=Join-Path $outputPath "$run.stdout.log"
    $stderr=Join-Path $outputPath "$run.stderr.log"
    $process=Start-Process -FilePath $exePath -ArgumentList @('--measure-container',('"'+$artifactPath+'"')) -WorkingDirectory ([IO.Path]::GetDirectoryName($exePath)) -WindowStyle Hidden -RedirectStandardOutput $stdout -RedirectStandardError $stderr -PassThru
    $peak=0L
    while(!$process.HasExited) {
        try {$peak=[Math]::Max($peak,$process.PeakWorkingSet64)} catch {}
        Start-Sleep -Milliseconds 20
        $process.Refresh()
    }
    if($process.ExitCode -ne 0){throw "Run $run failed: $(Get-Content $stderr -Raw)"}
    $results+=@{run=$run;peak_working_set_bytes=$peak;line=(Get-Content $stdout -Raw).Trim()}
}
[IO.File]::WriteAllText((Join-Path $outputPath 'results.json'),(@{exe=$exePath;exe_sha256=(Get-FileHash $exePath).Hash;artifact=$artifactPath;artifact_sha256=(Get-FileHash $artifactPath).Hash;results=$results;caveat='Fresh process and engine byte cache per run. OS file cache not flushed. Process peak working set sampled every 20ms; not total allocated bytes.'}|ConvertTo-Json -Depth 5))
$results | Format-List
