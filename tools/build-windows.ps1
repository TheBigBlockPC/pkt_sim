param(
    [string]$MsysRoot = "C:\msys64",
    [string]$BuildDir = "build/windows",
    [int]$Jobs = [Environment]::ProcessorCount
)
$ErrorActionPreference = "Stop"
$source = Split-Path -Parent $PSScriptRoot
$prefix = Join-Path $MsysRoot "ucrt64"
if ($env:MSYSTEM_PREFIX -and (Test-Path "$env:MSYSTEM_PREFIX/bin/g++.exe")) { $prefix = $env:MSYSTEM_PREFIX }
$bin = Join-Path $prefix "bin"
if (!(Test-Path (Join-Path $bin "g++.exe"))) {
    throw "Install MSYS2 UCRT64 and the packages listed in README_cpp.md (Windows build)."
}
$env:PATH = "$bin;$env:PATH"
if (![IO.Path]::IsPathRooted($BuildDir)) { $BuildDir = Join-Path $source $BuildDir }
function Run([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE" }
}
Run "cmake" @("-S", $source, "-B", $BuildDir, "-G", "Ninja",
    "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_CXX_COMPILER=$bin/g++.exe",
    "-DCMAKE_C_COMPILER=$bin/gcc.exe",
    "-DCMAKE_PREFIX_PATH=$prefix", "-DPKT_WINDOWS_RUNTIME_DIR=$bin", "-DBUILD_TESTING=ON")
Run "cmake" @("--build", $BuildDir, "--parallel", "$Jobs")
# pkt_device_assets runs as part of the build and is installed under assets/devices.
Run "ctest" @("--test-dir", $BuildDir, "--output-on-failure")
$portable = Join-Path $BuildDir "portable"
Run "cmake" @("--install", $BuildDir, "--prefix", $portable)
Run "cpack" @("--config", "$BuildDir/CPackConfig.cmake", "-B", $BuildDir)
Write-Host "Portable application: $portable\pkt_app.exe"
Write-Host "ZIP archive: $BuildDir\pkt-sim-windows-x64.zip"
