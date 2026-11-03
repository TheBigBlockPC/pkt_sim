param(
    [string]$VcpkgRoot = $env:VCPKG_ROOT,
    [string]$BuildDir = "build/windows-msvc",
    [ValidateRange(1, 1024)]
    [int]$Jobs = [Math]::Min(4, [Environment]::ProcessorCount),
    [switch]$SkipGraphicsTests
)
$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest
if ($env:OS -ne "Windows_NT") { throw "This script requires Windows x64." }
$source = Split-Path -Parent $PSScriptRoot
if (!$VcpkgRoot) {
    # A normal terminal does not retain the VCPKG_ROOT set during setup.
    $defaultVcpkgRoot = Join-Path $env:USERPROFILE "vcpkg"
    if (Test-Path (Join-Path $defaultVcpkgRoot "scripts/buildsystems/vcpkg.cmake")) {
        $VcpkgRoot = $defaultVcpkgRoot
    }
}
if (!$VcpkgRoot) {
    throw "Set VCPKG_ROOT or pass -VcpkgRoot C:\path\to\vcpkg. See doc/build-from-source.md."
}
$VcpkgRoot = (Resolve-Path $VcpkgRoot).Path
$toolchain = Join-Path $VcpkgRoot "scripts/buildsystems/vcpkg.cmake"
if (!(Test-Path $toolchain) -or !(Test-Path (Join-Path $VcpkgRoot "vcpkg.exe"))) {
    throw "Bootstrap vcpkg first: run $VcpkgRoot\bootstrap-vcpkg.bat -disableMetrics"
}
if (![IO.Path]::IsPathRooted($BuildDir)) { $BuildDir = Join-Path $source $BuildDir }
$BuildDir = [IO.Path]::GetFullPath($BuildDir)
$cmake = (Get-Command cmake.exe -ErrorAction Stop).Source
$cmakeBin = Split-Path -Parent $cmake
function Run([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE" }
}
# The VS generator discovers MSVC and the Windows SDK from a normal terminal.
# Manifest mode installs the native dependencies during configure.
Run $cmake @("-S", $source, "-B", $BuildDir, "-G", "Visual Studio 17 2022", "-A", "x64",
    "-DCMAKE_TOOLCHAIN_FILE=$toolchain", "-DVCPKG_TARGET_TRIPLET=x64-windows",
    "-DPKT_USE_CRYPTOPP=ON", "-DBUILD_TESTING=ON")
Run $cmake @("--build", $BuildDir, "--config", "Release", "--parallel", "$Jobs")
$testArguments = @("--test-dir", $BuildDir, "-C", "Release", "--output-on-failure", "--no-tests=error")
if ($SkipGraphicsTests) { $testArguments += @("-E", "^(renderer_regression|gl_core_regression)$") }
Run (Join-Path $cmakeBin "ctest.exe") $testArguments
$portable = Join-Path $BuildDir "portable"
Run $cmake @("--install", $BuildDir, "--config", "Release", "--prefix", $portable)
Run (Join-Path $cmakeBin "cpack.exe") @("--config", "$BuildDir/CPackConfig.cmake", "-C", "Release", "-B", $BuildDir)
Write-Host "Portable application: $portable\pkt_app.exe"
Write-Host "ZIP archive: $BuildDir\pkt-sim-windows-x64.zip"
