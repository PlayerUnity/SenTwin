param([switch]$Apply)
$ErrorActionPreference = 'Stop'
$repo = [IO.Path]::GetFullPath((Split-Path $PSScriptRoot -Parent))
$former = -join [char[]](78,101,120,117,115)
$backup = Join-Path $repo ('build/sentwin-branding-backup-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
$encoding = [Text.UTF8Encoding]::new($false, $true)
$allowed = @('.h','.cpp','.cs','.csproj','.slnx','.json','.md','.txt','.cmake','.in','.py','.ps1','.sh','.rc','.vert','.frag','.comp','.glsl','.gitignore','.gitkeep')
$paths = @(git -C $repo -c core.quotepath=false ls-files --cached --others --exclude-standard | Sort-Object -Unique)
function Convert-Brand([string]$value) {
    $value = $value.Replace($former+' Engine','SenTwin').Replace($former+'Engine','SenTwin')
    $value = $value.Replace($former.ToUpper()+'ENGINE','SENTWIN').Replace($former.ToLower()+'engine','sentwin')
    $value = $value.Replace($former.ToUpper(),'SENTWIN').Replace($former.ToLower(),'sentwin').Replace($former,'SenTwin')
    return [regex]::Replace($value,[regex]::Escape($former),'SenTwin',[Text.RegularExpressions.RegexOptions]::IgnoreCase)
}
$changed = 0
$blocked = [Collections.Generic.List[string]]::new()
foreach ($relative in $paths) {
    if ($relative -match '(^|/)(bin|obj|__pycache__|\.git|\.vs)/') { continue }
    $path = Join-Path $repo $relative
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { continue }
    if ([IO.Path]::GetExtension($path).ToLowerInvariant() -notin $allowed -and [IO.Path]::GetFileName($path) -ne '.gitignore') { continue }
    $original = [IO.File]::ReadAllText($path,$encoding)
    $updated = Convert-Brand $original
    if ($updated -ceq $original) { continue }
    $changed++
    if ($Apply) {
        $saved = Join-Path $backup $relative
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($saved)) | Out-Null
        if (!(Test-Path -LiteralPath $saved)) { [IO.File]::Copy($path,$saved,$false) }
        try { [IO.File]::WriteAllText($path,$updated,$encoding) }
        catch { $blocked.Add($relative); Write-Warning ("File is in use: " + $relative) }
    }
}
if ($blocked.Count) {
    Write-Output "Text migration incomplete; blocked files: $($blocked.Count). No path renames performed."
    Write-Output "Original file backup: $backup"
    exit 1
}
# Resolve every rename before moving. Never move the workspace root or generated output.
$renames = @{}
foreach ($relative in $paths) {
    $parts = $relative -split '/'
    for ($i=0; $i -lt $parts.Count; $i++) {
        if ($parts[$i] -notmatch [regex]::Escape($former)) { continue }
        $source = Join-Path $repo (($parts[0..$i]) -join '/')
        if (Test-Path -LiteralPath $source) { $renames[$source] = Convert-Brand $parts[$i] }
    }
}
foreach ($source in ($renames.Keys | Sort-Object Length -Descending)) {
    $target = Join-Path ([IO.Path]::GetDirectoryName($source)) $renames[$source]
    if (!$source.StartsWith($repo+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)) { throw 'Rename outside workspace' }
    if (Test-Path -LiteralPath $target) { throw "Rename target already exists: $target" }
    if ($Apply) { Rename-Item -LiteralPath $source -NewName $renames[$source] }
}
Write-Output "Text files: $changed; renamed entries: $($renames.Count); applied: $Apply"
if ($Apply) { Write-Output "Original file backup: $backup" }
