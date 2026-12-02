param([Parameter(Mandatory=$true)][string]$Measurement)
$ErrorActionPreference='Stop'
$trace=Join-Path $Measurement 'trace.log'
$columns=@();$frames=@{};$outline=$null;$gpuReady=$null
$commit=$null;$finalize=$null;$overruns=0;$slices=0;$maxRetained=0L;$validationErrors=0
foreach($line in [IO.File]::ReadLines([IO.Path]::GetFullPath($trace))) {
    if($line -match 'FRAME_SAMPLE_SCHEMA (.+)$'){$columns=$Matches[1].Split(',')}
    elseif($line -match '\] FRAME_SAMPLE Id=(\d+) Context=(\d+) Flags=(\d+) Values=(.+)$') {
        $id=[long]$Matches[1];$flags=[int]$Matches[3];$values=$Matches[4].Split(',')
        if(($flags -band 1) -ne 0 -and ($flags -band 2) -eq 0){
            $row=@{};for($i=0;$i -lt $columns.Count;$i++){$row[$columns[$i]]=[double]::Parse($values[$i],[Globalization.CultureInfo]::InvariantCulture)}
            $row['LoadMaintenance']=$row.AssetCommit+$row.UploadMaintenance
            $frames[$id]=$row
        }
    }
    if($line -match 'FirstCompleteOutlineEndToEnd=([0-9.]+) ms'){$outline=[double]$Matches[1]}
    if($line -match 'GpuUploadTotal=([0-9.]+) ms'){$gpuReady=[double]$Matches[1]}
    if($line -match 'MainCommitMs=([0-9.]+)'){$commit=[double]$Matches[1]}
    if($line -match 'MODEL_COMMIT_FINALIZE .*InstanceMs=([0-9.]+)'){$finalize=[double]$Matches[1]}
    if($line -match 'MODEL_COMMIT_SLICE '){$slices++;if($line -match 'Overrun=true'){$overruns++}}
    if($line -match 'RetainedUploadBytes=(\d+)'){$maxRetained=[Math]::Max($maxRetained,[long]$Matches[1])}
    if($line -match '(Validation Error:|VUID-)'){$validationErrors++}
}
$summaries=@{}
foreach($name in @('HostFrame','AssetCommit','UploadMaintenance','LoadMaintenance','GpuWaitCPU','TextureMaintenance')) {
    $values=@($frames.Values | ForEach-Object {$_[$name]} | Sort-Object)
    if(!$values.Count){continue}
    $summaries[$name]=@{samples=$values.Count;p50_ms=$values[[Math]::Max(0,[Math]::Ceiling($values.Count*.5)-1)];p95_ms=$values[[Math]::Max(0,[Math]::Ceiling($values.Count*.95)-1)];max_ms=$values[-1]}
}
$resources=Get-Content (Join-Path $Measurement 'resources.json') -Raw | ConvertFrom-Json
$result=@{loading_frames=$frames.Count;stages=$summaries;first_complete_outline_end_to_end_ms=$outline;gpu_preparation_to_ready_ms=$gpuReady;handoff_ms=$commit;instance_ms=$finalize;mesh_slices=$slices;slice_overruns=$overruns;observed_retained_upload_bytes=$maxRetained;peak_working_set_mib=($resources.samples.peak_working_set_mib | Measure-Object -Maximum).Maximum;validation_log_matches=$validationErrors;exit_code=$resources.exit_code;scope='Existing Loading flag, excluding Resize. Exclusive AssetCommit + UploadMaintenance; not a GPU-only transfer duration. One run, frame percentiles are not repeated-load percentiles.'}
$active=@($frames.Values | Where-Object {$_.LoadMaintenance -ge 1.0})
$activeStages=@{}
foreach($name in @('HostFrame','LoadMaintenance')) {
    $values=@($active | ForEach-Object {$_[$name]} | Sort-Object)
    if($values.Count){$activeStages[$name]=@{samples=$values.Count;p50_ms=$values[[Math]::Max(0,[Math]::Ceiling($values.Count*.5)-1)];p95_ms=$values[[Math]::Max(0,[Math]::Ceiling($values.Count*.95)-1)];max_ms=$values[-1]}}
}
$result.active_maintenance_frames=$activeStages
$result | ConvertTo-Json -Depth 6
