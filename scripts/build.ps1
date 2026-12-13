<#
.SYNOPSIS
  Builds fractal-viewer.exe inside the Docker build container.
.EXAMPLE
  ./scripts/build.ps1                # release build
  ./scripts/build.ps1 -Config debug
  ./scripts/build.ps1 -Clean -Run
#>
param(
  [ValidateSet('release', 'debug')] [string] $Config = 'release',
  [switch] $Clean,
  [switch] $Run
)
$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot -Parent
$image = 'fractal-viewer-build:latest'
$preset = "win-$Config"

docker build -t $image -f "$root/docker/Dockerfile" "$root/docker"
if ($LASTEXITCODE) { throw "docker build failed" }

if ($Clean) { Remove-Item -Recurse -Force "$root/build/$preset" -ErrorAction SilentlyContinue }

docker run --rm -v "${root}:/src" -w /src $image `
  bash -c "cmake --preset $preset && cmake --build --preset $preset"
if ($LASTEXITCODE) { throw "build failed" }

$exe = Join-Path $root "build/$preset/fractal-viewer.exe"
Write-Host "Built $exe"
if ($Run) { & $exe }
