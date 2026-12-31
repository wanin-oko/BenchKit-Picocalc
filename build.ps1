# Cross-compile BenchKit for the Luckfox Lyra (ARMv7 hard-float) from Windows.
# Uses zig as a self-contained C++ cross compiler and links statically against
# musl, so the binary runs on Calculinux, LyraCalc OS, Buildroot and Ubuntu.
#   .\build.ps1            -> dist\benchkit
#   $env:ZIG = "C:\path\zig.exe"; .\build.ps1
param([string]$Version = "2.5.0")
$ErrorActionPreference = "Continue"
$zig = if ($env:ZIG) { $env:ZIG } elseif (Get-Command zig -ErrorAction SilentlyContinue) { "zig" } else { "$env:USERPROFILE\tools\zig-windows-x86_64-0.13.0\zig.exe" }
Set-Location $PSScriptRoot
New-Item -ItemType Directory -Force dist | Out-Null
$src = Get-ChildItem -Recurse src -Filter *.cpp | ForEach-Object { $_.FullName }
& $zig c++ -target arm-linux-musleabihf -mcpu=cortex_a7 -std=c++17 -O2 -Wall -static -s `
    "-DBENCHKIT_VERSION=\`"$Version\`"" -o dist/benchkit @src 2>&1 | ForEach-Object { "$_" }
if ($LASTEXITCODE -ne 0) { throw "build failed" }
Copy-Item -Force deploy\* dist\
Write-Host "built dist\benchkit ($((Get-Item dist\benchkit).Length) bytes)"

