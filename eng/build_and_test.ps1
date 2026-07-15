# Builds the library and runs the complete test suite on Windows.
param(
    [ValidateSet("Win32", "x64")]
    [string]$Architecture = "x64",
    [string]$BuildDirectory = "build/windows-$Architecture"
)

$ErrorActionPreference = "Stop"

cmake -S . -B $BuildDirectory -A $Architecture -Disotpp_BUILD_TEST=ON
if ($LASTEXITCODE -ne 0) {
    Write-Host "::error title=CMake configure failed::cmake exited with code $LASTEXITCODE"
    throw "CMake configure failed with exit code $LASTEXITCODE"
}

cmake --build $BuildDirectory --config Release --parallel
if ($LASTEXITCODE -ne 0) {
    Write-Host "::error title=CMake build failed::cmake exited with code $LASTEXITCODE; see the compiler diagnostics above"
    throw "CMake build failed with exit code $LASTEXITCODE"
}

ctest --test-dir $BuildDirectory --build-config Release --output-on-failure
if ($LASTEXITCODE -ne 0) {
    Write-Host "::error title=Tests failed::ctest exited with code $LASTEXITCODE; see the test output above"
    throw "Tests failed with exit code $LASTEXITCODE"
}
