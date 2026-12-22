<#
.SYNOPSIS
  Renders the reference views and compares them with docs/reference.
.EXAMPLE
  ./scripts/check-views.ps1
  ./scripts/check-views.ps1 -Exe build/win-release/fractal-viewer.exe
  ./scripts/check-views.ps1 -Update   # replace the reference images
#>
param(
  [string] $Exe = 'build/dev/fractal-viewer.exe',
  [double] $MaxDiffPercent = 2.0,
  [switch] $Update
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$root = Split-Path $PSScriptRoot -Parent
$exePath = if ([IO.Path]::IsPathRooted($Exe)) { $Exe } else { Join-Path $root $Exe }
if (-not (Test-Path $exePath)) { throw "$exePath not found; build it first (see AGENTS.md)" }
$refDir = Join-Path $root 'docs/reference'
$outDir = if ($Update) { $refDir } else { Join-Path $root 'build/check-views' }
New-Item -ItemType Directory -Force $outDir | Out-Null

$sx = '-0.743643887037158704752191506114774'; $sy = '0.131825904205311970493132056385139'
$gx = '0.35496449444422395'; $gy = '0.83488085400956669'
$views = [ordered]@{
  'mandelbrot-overview'     = "--fractal mandelbrot --view -0.6 0 2.6 --precision float --iterations 1000"
  'mandelbrot-1e-9-df64'    = "--fractal mandelbrot --view $sx $sy 1e-9 --precision df64 --iterations 8000"
  'mandelbrot-1e-20-fp32'   = "--fractal mandelbrot --view $sx $sy 1e-20 --precision perturbation --iterations 20000"
  'mandelbrot-1e-100'       = "--fractal mandelbrot --view 0 1 1e-100 --precision perturbation --iterations 50000"
  'julia-overview'          = "--fractal julia --view 0 0 2.6 --precision float --iterations 1000"
  'julia-1e-13'             = "--fractal julia --view -1.2507642764555982 -0.05024043311309743 1e-13 --precision perturbation --iterations 5000"
  # Off-center near the critical point: shows a straight seam if reference precision is too low.
  'julia-1e-34-near-zero'   = "--fractal julia --params 0,1 --view 0.00000000000000000000000000000000003 -0.00000000000000000000000000000000002 1e-34 --precision perturbation --iterations 20000"
  'burning-ship-overview'   = "--fractal burning_ship --view -0.45 0.5 2.8 --precision float --iterations 1000"
  'apollonian-overview'     = "--fractal apollonian --view 0 0 2.2 --precision float --iterations 1000"
  # Turns into two flat areas if the circle constants lose fp64 accuracy.
  'apollonian-1e-12'        = "--fractal apollonian --view $gx $gy 1e-12 --precision double --iterations 5000"
}

function Get-DiffPercent([string] $a, [string] $b) {
  $x = [System.Drawing.Bitmap]::new($a); $y = [System.Drawing.Bitmap]::new($b)
  try {
    if ($x.Size -ne $y.Size) { return 100.0 }
    $diff = 0; $n = 0
    for ($i = 0; $i -lt $x.Width; $i += 2) {
      for ($j = 0; $j -lt $x.Height; $j += 2) {
        $p = $x.GetPixel($i, $j); $q = $y.GetPixel($i, $j); $n++
        if ([math]::Abs($p.R - $q.R) + [math]::Abs($p.G - $q.G) + [math]::Abs($p.B - $q.B) -gt 30) { $diff++ }
      }
    }
    return 100.0 * $diff / $n
  } finally { $x.Dispose(); $y.Dispose() }
}

$failed = 0
foreach ($name in $views.Keys) {
  $png = Join-Path $outDir "$name.png"
  Remove-Item $png -ErrorAction Ignore
  $p = Start-Process $exePath -ArgumentList "$($views[$name]) --size 480x270 --export `"$png`"" -Wait -PassThru -NoNewWindow
  if ($p.ExitCode -ne 0 -or -not (Test-Path $png)) { Write-Host "FAIL  $name (did not render)"; $failed++; continue }
  if ($Update) { Write-Host "saved $name"; continue }
  $ref = Join-Path $refDir "$name.png"
  if (-not (Test-Path $ref)) { Write-Host "FAIL  $name (no reference image)"; $failed++; continue }
  $d = Get-DiffPercent $png $ref
  $ok = $d -le $MaxDiffPercent
  if (-not $ok) { $failed++ }
  Write-Host ('{0}  {1}  {2:N2}% differ' -f $(if ($ok) { 'ok  ' } else { 'FAIL' }), $name, $d)
}
if ($failed) { Write-Host "$failed view(s) failed"; exit 1 }
