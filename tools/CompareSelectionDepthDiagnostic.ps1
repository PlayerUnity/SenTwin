param(
    [Parameter(Mandatory)][string]$Before,
    [Parameter(Mandatory)][string]$After,
    [int]$X = 600, [int]$Y = 200,
    [int]$Width = 665, [int]$Height = 260
)
# Analyze real Editor screenshots taken with SENTWIN_SELECTION_VIEW=depth.
# The default rectangle is the documented terrain-interior probe, below the
# toolbar/gizmo, for the 1920x1032 fixed-window fixture. It is not a general
# silhouette comparison and does not hide errors from an outline baseline.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
function Measure-DepthDiagnostic([System.Drawing.Bitmap]$Image) {
    if ($Width -le 0 -or $Height -le 0 -or $X -lt 0 -or $Y -lt 0 -or
        $X + $Width -gt $Image.Width -or $Y + $Height -gt $Image.Height) {
        throw 'Probe rectangle must be inside the screenshot.'
    }
    $red = 0; $green = 0
    for ($row = $Y; $row -lt $Y + $Height; ++$row) {
        for ($column = $X; $column -lt $X + $Width; ++$column) {
            $pixel = $Image.GetPixel($column, $row)
            if ($pixel.R -ge 240 -and $pixel.G -le 15 -and $pixel.B -le 15) { ++$red }
            if ($pixel.G -ge 240 -and $pixel.R -le 15 -and $pixel.B -le 15) { ++$green }
        }
    }
    return @{ depth_rejected_pixels = $red; depth_accepted_pixels = $green }
}
$beforeImage = [System.Drawing.Bitmap]::FromFile((Resolve-Path -LiteralPath $Before))
try {
    $afterImage = [System.Drawing.Bitmap]::FromFile((Resolve-Path -LiteralPath $After))
    try {
        if ($beforeImage.Size -ne $afterImage.Size) { throw 'Window dimensions differ; recapture before comparing.' }
        $beforeResult = Measure-DepthDiagnostic $beforeImage
        $afterResult = Measure-DepthDiagnostic $afterImage
        @{
            probe = @($X, $Y, $Width, $Height); pixels = $Width * $Height
            before = $beforeResult; after = $afterResult
            note = 'Selected terrain interior only; same camera/scene must also be checked in Trace.'
        } | ConvertTo-Json -Depth 4
        if ($beforeResult.depth_rejected_pixels -lt 1000) { throw 'Input does not reproduce substantial depth rejection.' }
        if ($afterResult.depth_rejected_pixels -ne 0) { throw 'Depth rejection remains in the terrain probe.' }
        if ($afterResult.depth_accepted_pixels -lt $beforeResult.depth_rejected_pixels) {
            throw 'Rejected coverage was not restored as accepted coverage.'
        }
    } finally { $afterImage.Dispose() }
} finally { $beforeImage.Dispose() }
