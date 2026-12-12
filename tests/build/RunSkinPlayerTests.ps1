param(
    [Parameter(Mandatory = $true)][string]$Builder,
    [Parameter(Mandatory = $true)][string]$PlayerDirectory,
    [switch]$Animation
)
$ErrorActionPreference = 'Stop'
$run = Join-Path ([IO.Path]::GetTempPath()) ("sentwin-skin-" + [Guid]::NewGuid().ToString('N').Substring(0, 10))
$cwd = Join-Path $run 'WorkingDirectory'
New-Item -ItemType Directory -Path $cwd | Out-Null
Write-Output "Skin validation evidence $run"
$buildMode = if ($Animation) { '--animation-rig-package' } else { '--skin-rig-package' }
& $Builder $buildMode (Join-Path $run 'Project') $PlayerDirectory
if ($LASTEXITCODE -ne 0) { throw 'Rig fixture verification or package build failed.' }
Move-Item -LiteralPath (Join-Path $run 'Project') -Destination (Join-Path $run 'OfflineProject')

$validation = $true
$poses = if ($Animation) { @('Animated') } else { @('Bind', 'Posed') }
foreach ($pose in $poses) {
    $package = Join-Path $run ($pose + 'Player')
    $report = Join-Path $run ($pose + '.jsonl')
    $capture = Join-Path $run ($pose + '.ppm')
    $stdout = Join-Path $run ($pose + '-stdout.log')
    $stderr = Join-Path $run ($pose + '-stderr.log')
    $forbidden = Get-ChildItem -LiteralPath $package -File -Recurse | Where-Object {
        $_.Extension -in '.fbx', '.obj', '.gltf', '.glb', '.mesh' -or
        $_.Name -match 'assimp|meshoptimizer|SenTwinEditor|SenTwinHub'
    }
    if ($forbidden) { throw ($forbidden.FullName -join [Environment]::NewLine) }
    $env:SENTWIN_SCENE_DIAGNOSTICS = $report
    $env:SENTWIN_VULKAN_VALIDATION = '1'
    if ($Animation) {
        $capture = Join-Path $run 'Posed.ppm'
        $env:SENTWIN_TEST_SKIN_CAPTURE = Join-Path $run 'Bind.ppm'
        $env:SENTWIN_TEST_ANIMATION_CAPTURE = $capture
    } else {
        $env:SENTWIN_TEST_SKIN_CAPTURE = $capture
        Remove-Item Env:SENTWIN_TEST_ANIMATION_CAPTURE -ErrorAction SilentlyContinue
    }
    $launch = @{
        FilePath = Join-Path $package 'SenTwinPlayer.exe'
        WorkingDirectory = $cwd
        WindowStyle = 'Hidden'
        PassThru = $true
        RedirectStandardOutput = $stdout
        RedirectStandardError = $stderr
    }
    $process = Start-Process @launch
    $null = $process.Handle
    try {
        $deadline = [DateTime]::UtcNow.AddSeconds(45)
        while (!$process.HasExited -and [DateTime]::UtcNow -lt $deadline -and
            !(Test-Path -LiteralPath $capture)) {
            Start-Sleep -Milliseconds 200
            $process.Refresh()
        }
        if (!$process.HasExited -and (!$process.CloseMainWindow() -or !$process.WaitForExit(10000))) {
            throw 'Player did not close normally.'
        }
        $process.WaitForExit()
        $process.Refresh()
        if ($process.ExitCode -ne 0 -or !(Test-Path -LiteralPath $capture)) {
            Get-Content -LiteralPath $stdout -Tail 18
            Get-Content -LiteralPath $stderr -Tail 18
            throw "$pose rig did not reach Vulkan readback."
        }
        $closed = Get-Content -LiteralPath $report -Tail 1 | ConvertFrom-Json
        if ($closed.type -ne 'closed' -or $closed.validation_errors -ne 0 -or
            $closed.admission_outstanding -ne 0 -or $closed.resource_peaks.mesh_uploads -ne 1) {
            throw "$pose rig expected one shared GPU upload and clean Vulkan shutdown."
        }
        if (!$closed.validation_enabled) { $validation = $false }
        Select-String -LiteralPath $stdout -Pattern 'Player render summary:.*SkinnedDrawCalls=[1-9]' |
            ForEach-Object { $_.Line }
    } finally {
        if (!$process.HasExited) { Stop-Process -Id $process.Id }
    }
}

Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Text;
public static class SkinReadback {
    public static string Compare(string before, string after) {
        byte[] a = File.ReadAllBytes(before), b = File.ReadAllBytes(after);
        int start = 0;
        for (int nl = 0; nl < 3; ++start) if (a[start] == 10) ++nl;
        string[] header = Encoding.ASCII.GetString(a, 0, start).Split((char[])null, StringSplitOptions.RemoveEmptyEntries);
        int width = int.Parse(header[1]), height = int.Parse(header[2]);
        if (a.Length != b.Length || a.Length != start + 3 * width * height ||
            Encoding.ASCII.GetString(a, 0, start) != Encoding.ASCII.GetString(b, 0, start))
            throw new Exception("Mismatched capture format");
        int leftMinA = width, leftMinB = width, leftMaxA = -1, leftMaxB = -1;
        int oldLeft = 0, newLeft = 0, right = 0, rightMaskChanges = 0;
        for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
            int i = start + (x + y * width) * 3;
            bool redA = a[i] > 80 && a[i] > a[i+1] * 2 && a[i] > a[i+2] * 2;
            bool redB = b[i] > 80 && b[i] > b[i+1] * 2 && b[i] > b[i+2] * 2;
            if (x < width / 2) {
                if (redA) { ++oldLeft; leftMinA = Math.Min(x, leftMinA); leftMaxA = Math.Max(x, leftMaxA); }
                if (redB) { ++newLeft; leftMinB = Math.Min(x, leftMinB); leftMaxB = Math.Max(x, leftMaxB); }
            } else {
                if (redA) ++right;
                if (redA != redB) ++rightMaskChanges;
            }
        }
        string summary = String.Format("Left mask {0}-{1} -> {2}-{3}, coverage {4} -> {5}; unchanged right instance {6} pixels, changes {7}",
            leftMinA, leftMaxA, leftMinB, leftMaxB, oldLeft, newLeft, right, rightMaskChanges);
        if (oldLeft < 100 || right < 100 || Math.Abs(leftMinB - leftMinA) > 1 ||
            leftMaxB - leftMaxA < width / 20 || newLeft < oldLeft * 1.4 || rightMaskChanges != 0)
            throw new Exception("Rendered deformation or pose isolation assertion failed. " + summary);
        return summary;
    }
}
'@
[SkinReadback]::Compare((Join-Path $run 'Bind.ppm'), (Join-Path $run 'Posed.ppm'))
if (!$validation) {
    Write-Output 'Vulkan readback passed. Vulkan Validation was unavailable.'
    exit 77
}
