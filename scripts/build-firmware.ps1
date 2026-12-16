<#
.SYNOPSIS
  Builds the Round firmware with the pinned sketch.yaml profile (xiao-s3) and puts the outputs in
  build/esp32.esp32.XIAO_ESP32S3 (the folder `arduino-cli compile --export-binaries` and CI use).

.DESCRIPTION
  The same build as `arduino-cli compile --profile xiao-s3 .`, with a fixed output folder. Never uploads.
  scripts/remote-build.ps1 runs this script on a build PC, so a local and a remote build are the same build.
  - config.h (gitignored) must exist; if it does not, it is copied from config.example.h (SERIAL_DEBUG 0).
  - -SerialDebug 0 or 1 defines SERIAL_DEBUG on the command line (config.h and log.h only define it when it is not
    defined yet). Without it, config.h decides.
  - Outputs: build/esp32.esp32.XIAO_ESP32S3/hue-round-switch.ino.bin, .bootloader.bin, .partitions.bin, .merged.bin, .elf, .map.

.EXAMPLE
  pwsh -NoProfile -File scripts/build-firmware.ps1
  pwsh -NoProfile -File scripts/build-firmware.ps1 -SerialDebug 1
#>
[CmdletBinding()]
param(
    # -1: config.h decides. 0 or 1: SERIAL_DEBUG for this build.
    [ValidateRange(-1, 1)]
    [int]$SerialDebug = -1,
    # Where the outputs go. Default: build/esp32.esp32.XIAO_ESP32S3.
    [string]$OutputDir,
    # arduino-cli's build folder (objects). Default: arduino-cli's own temp folder for this sketch path.
    [string]$BuildPath,
    # Build everything again (arduino-cli --clean).
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'
$started = Get-Date
$root = Split-Path -Parent $PSScriptRoot
$sketch = Split-Path -Leaf $root
if ($sketch -ne 'hue-round-switch') {
    throw "build-firmware: the sketch folder must be named hue-round-switch (it is $sketch)"
}
if (-not $OutputDir) { $OutputDir = Join-Path $root 'build/esp32.esp32.XIAO_ESP32S3' }
$OutputDir = [IO.Path]::GetFullPath($OutputDir)
if (-not (Get-Command arduino-cli -ErrorAction SilentlyContinue)) { throw 'build-firmware: arduino-cli is not on PATH' }

$config = Join-Path $root 'config.h'
if (-not (Test-Path $config)) {
    Copy-Item (Join-Path $root 'config.example.h') $config
    Write-Host 'build-firmware: config.h was missing; copied from config.example.h'
}

$cliArgs = @('compile', '--profile', 'xiao-s3', '--output-dir', $OutputDir)
if ($BuildPath) { $cliArgs += @('--build-path', [IO.Path]::GetFullPath($BuildPath)) }
if ($Clean) { $cliArgs += '--clean' }
if ($SerialDebug -ne -1) {
    $cliArgs += @('--build-property', "compiler.cpp.extra_flags=-DSERIAL_DEBUG=$SerialDebug",
                  '--build-property', "compiler.c.extra_flags=-DSERIAL_DEBUG=$SerialDebug")
}
$cliArgs += $root

New-Item -ItemType Directory -Force $OutputDir | Out-Null
# Never leave an older output that looks like this build's.
Get-ChildItem -LiteralPath $OutputDir -File -Filter "$sketch.ino.*" | Remove-Item -Force

Write-Host "build-firmware: arduino-cli $($cliArgs -join ' ')"
& arduino-cli @cliArgs
$code = $LASTEXITCODE
$secs = [int]((Get-Date) - $started).TotalSeconds
if ($code -ne 0) {
    Get-ChildItem -LiteralPath $OutputDir -File -Filter "$sketch.ino.*" -ErrorAction SilentlyContinue | Remove-Item -Force
    Write-Host "build-firmware: FAILED (arduino-cli exit code $code, $secs s)"
} else {
    Write-Host "build-firmware: OK ($OutputDir, $secs s)"
}
exit $code
