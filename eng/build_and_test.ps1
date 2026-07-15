# Builds the library and runs the complete test suite on Windows.
param(
    [ValidateSet("Win32", "x64")]
    [string]$Architecture = "x64",
    [string]$BuildDirectory = "build/windows-$Architecture"
)

$ErrorActionPreference = "Stop"

cmake -S . -B $BuildDirectory -A $Architecture -Disotpp_BUILD_TEST=ON
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }

cmake --build $BuildDirectory --config Release --parallel
if ($LASTEXITCODE -ne 0) { throw "CMake build failed" }

ctest --test-dir $BuildDirectory --build-config Release --output-on-failure
if ($LASTEXITCODE -ne 0) { throw "Tests failed" }
