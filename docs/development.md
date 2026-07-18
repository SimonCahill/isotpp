# Building and testing

## CMake options

| Option | Default | Effect |
| --- | --- | --- |
| `isotpp_BUILD_STATIC` | `OFF` | Build a static library instead of a shared library |
| `isotpp_BUILD_TEST` | `OFF` | Build and register the test executables |
| `isotpp_DEBUG` | `OFF` | Add debug definitions and disable optimization |
| `isotpp_SUPER_OPTIMISED` | `OFF` | Request `-O3` or MSVC `/O2` |
| `isotpp_ENABLE_COVERAGE` | `OFF` | Add GCC gcov instrumentation; requires GCC |

The project sets C++17 with compiler extensions disabled and links CMake's
`Threads::Threads` target publicly.

## Local build and test

On Linux, macOS, or another environment with Bash, CMake, Ninja, and a C++17
compiler:

```sh
bash eng/build_and_test.sh
```

The optional first argument changes the build directory:

```sh
bash eng/build_and_test.sh build/my-build
```

The equivalent manual commands are:

```sh
cmake -S . -B build/local -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -Disotpp_BUILD_TEST=ON
cmake --build build/local --parallel
ctest --test-dir build/local --output-on-failure
```

On Windows with Visual Studio and PowerShell:

```powershell
./eng/build_and_test.ps1 -Architecture x64
./eng/build_and_test.ps1 -Architecture Win32
```

The test suite contains the main transport and frame-helper executable plus a
separate Windows macro-compatibility compile test.

## Coverage

Coverage requires GCC, gcovr, CMake, and Ninja:

```sh
bash eng/coverage.sh
```

Reports are written below `build/coverage/coverage` by default. The script
enforces 100% line, branch, and function coverage for the public headers and
implementation sources, with unreachable and exception-only branches excluded.

## Architecture containers

The shared development image is based on Debian and contains the compilers and
test tools. Docker Buildx and QEMU are needed when the selected platform differs
from the host:

```sh
bash eng/run_container.sh linux/amd64
bash eng/run_container.sh linux/s390x
bash eng/run_container.sh linux/amd64 coverage
```

Supported checked-in dev-container profiles are:

- `linux/386` (x86);
- `linux/amd64` (x86_64);
- `linux/arm/v7` (armhf);
- `linux/arm64` (aarch64);
- `linux/riscv64`; and
- `linux/s390x` (big-endian).

The GitHub Actions workflow runs all six Linux variants, coverage on x86_64,
and Windows x86 and x86_64. Equivalent tasks are available in `.vscode/tasks.json`.
