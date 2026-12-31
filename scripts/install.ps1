$ErrorActionPreference = "Stop"

$HerdrHome = if ($env:HERDR_APP_HOME) { $env:HERDR_APP_HOME } else { Join-Path $env:LOCALAPPDATA "herdr-app" }
$ModDir = Join-Path $HerdrHome "mods\dictate"
$BinDir = Join-Path $env:USERPROFILE ".local\bin"
$DataDir = Join-Path $env:USERPROFILE ".local\share\tinyasr"
$SrcDir = Split-Path -Parent $PSScriptRoot

New-Item -ItemType Directory -Force -Path $ModDir, $BinDir | Out-Null
Copy-Item -Force (Join-Path $SrcDir "mod.json"), (Join-Path $SrcDir "main.js"), (Join-Path $SrcDir "mic.svg") $ModDir
Copy-Item -Force (Join-Path $SrcDir "scripts\herdr-tinyasr.ps1") (Join-Path $BinDir "herdr-tinyasr.ps1")

Write-Host "Installed mod to $ModDir"
Write-Host "Installed helper to $BinDir\herdr-tinyasr.ps1"
if (-not (Test-Path (Join-Path $DataDir "herdr_tinyasr.exe"))) {
  Write-Host "Note: build native\herdr_tinyasr.c into $DataDir\herdr_tinyasr.exe (see README.md)."
}
Write-Host "Next: add the dictate-bar block to your Herdr layout and run:"
Write-Host "  herdr-app check `"$ModDir`""
