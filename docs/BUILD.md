# Building Hyperion from a clean checkout

Use a short local path such as C:\src\Hyperion. The project paths below are relative to the repository root. Use PowerShell 7 on x64 Windows. Keep game installations outside the repository. No game or server is required for the default builds or tests.

## Desktop and checks

Install the [.NET 8 SDK](https://dotnet.microsoft.com/en-us/download/dotnet/8.0) with Windows Desktop support. The release was built with SDK 8.0.404.

~~~powershell
dotnet build .\Hyperion.Desktop -c Release
dotnet run --project .\Telemetry.Tests -c Release
dotnet run --project .\WinChecks -c Release
~~~

Telemetry.Tests checks interval parsing, percentiles, lows, sampling coverage, focus, ABBA segmentation and session import. WinChecks starts disposable processes and tests CPU-set and priority changes. Game Mode and power preferences use a mock. The hybrid hardware branch depends on the host. Use a normal Windows interactive session and do not run multiple WinChecks instances simultaneously.

To run without installation, copy the monitor helper and its license into the build directory before starting Desktop.

~~~powershell
$desktop = '.\Hyperion.Desktop\bin\Release\net8.0-windows'
Copy-Item .\packaging\PresentMon* -Destination $desktop
& "$desktop\Hyperion.Desktop.exe"
~~~

## Installer

WiX 5.0.2 and .NET 8 were used for the published build. This command installs WiX in a repository-local ignored folder. Use a trusted NuGet source.

~~~powershell
dotnet tool install wix --version 5.0.2 --tool-path .\tools-cache\wix
.\packaging\build.ps1 -Wix (Resolve-Path .\tools-cache\wix\wix.exe).Path
Get-FileHash .\downloads\Hyperion-0.8.1-win-x64.msi
~~~

This rebuild replaces the installer and checksum in downloads. Work on a branch. The script checks the bundled Intel executable against its SHA-256 pin, publishes a framework-dependent x64 application, builds a per-user MSI and compares nine extracted payload hashes with the build inputs. The installer includes the application, monitoring library, manifests, PresentMon, license texts and guide. Build timestamps and package identifiers can change the MSI hash. The checksum distributed with a build applies only to that build.

Use a disposable Windows account or VM for an install, upgrade and uninstall test. Check the Start menu, stock startup, theme switch, both restoration paths and settings retention. The package verification step does not perform a live installation.

## Native runtime

Use Visual Studio 2022 with Desktop development with C++, the Windows SDK and CMake 3.20 or newer. This builds the scheduler and isolated checksum tests.

~~~powershell
cmake -S native -B build/runtime -G "Visual Studio 17 2022" -A x64
cmake --build build/runtime --config Release
ctest --test-dir build/runtime -C Release --output-on-failure
~~~

An optional MinGW-w64 UCRT checksum benchmark needs GCC, G++ and the zlib source from mtasa-blue revision 5bfe9d7746529cbd8db6b895d8cf7c946159be38. Point mta/build-benchmark.ps1 -Upstream at that separate checkout. The resulting build/checksum_benchmark.exe accepts a local directory of owned test data. Do not commit its inputs.

## Separate experiments

- [Standalone Win32](../standalone/README.md) has its own architecture and test requirements.
- [MTA integration](../integration/README.md) uses an exported development source tree and the offline Tests_Client build target. Read the exact pins and toolchain caveats first.
- The developer builds are separate from Desktop. The installer build never compiles or loads either game adapter.
