param(
    [Parameter(Mandatory=$true)][string]$PackageRoot,
    [Parameter(Mandatory=$true)][string]$EvidenceRoot,
    [int]$RuntimeSeconds=12
)
$ErrorActionPreference='Stop'
$package=(Resolve-Path -LiteralPath $PackageRoot).Path
$evidence=[IO.Path]::GetFullPath($EvidenceRoot)
if($evidence.StartsWith($package+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase) -or $evidence -eq $package) {
    throw 'Evidence must be outside the read-only Player package.'
}
if(Test-Path -LiteralPath $evidence) { throw 'Choose a new evidence directory.' }
New-Item -ItemType Directory -Path $evidence | Out-Null
$empty=New-Item -ItemType Directory -Path (Join-Path $evidence 'empty-working-directory')
function PackageHashes {
    $result=@{}
    Get-ChildItem -LiteralPath $package -Recurse -File | ForEach-Object {
        $result[$_.FullName.Substring($package.Length)]=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash
    }
    return $result
}
$before=PackageHashes
$process=Start-Process -FilePath (Join-Path $package 'SenTwinPlayer.exe') -WorkingDirectory $empty.FullName `
    -WindowStyle Hidden -RedirectStandardOutput (Join-Path $evidence 'stdout.log') `
    -RedirectStandardError (Join-Path $evidence 'stderr.log') -PassThru
Start-Sleep -Seconds ([Math]::Clamp($RuntimeSeconds,2,60))
$process.Refresh()
if($process.HasExited) { throw "Player exited before the close request: $($process.ExitCode). Evidence: $evidence" }
if(-not $process.CloseMainWindow()) { throw "Cannot request a normal window close; Player PID=$($process.Id). No forced termination was issued." }
if(-not $process.WaitForExit(30000)) { throw "Normal shutdown timed out; Player PID=$($process.Id). No forced termination was issued." }
$process.Refresh()
if($process.ExitCode -ne 0) { throw "Player exit=$($process.ExitCode). Evidence: $evidence" }
$after=PackageHashes
if($before.Count -ne $after.Count) { throw 'Player changed package file membership.' }
foreach($file in $before.Keys) { if($after[$file] -ne $before[$file]) { throw "Player modified package file: $file" } }
$stderr=Get-Content -LiteralPath (Join-Path $evidence 'stderr.log') -Raw
if($stderr -match 'VUID-|Validation Error|Validation Warning') { throw "Vulkan validation message requires review: $evidence" }
[pscustomobject]@{package=$package;exit_code=$process.ExitCode;seconds=$RuntimeSeconds;files=$before.Count;
    package_unchanged=$true;normal_window_close=$true;stderr_validation_matches=0} |
    ConvertTo-Json | Set-Content -LiteralPath (Join-Path $evidence 'result.json') -Encoding utf8
Get-Content -LiteralPath (Join-Path $evidence 'result.json')
