# Standalone GTA development sources

These are the Win32 source components from the standalone R2 development line. They are independent of the x64 desktop package and the MTA proposals. The offline experiments depend on one particular executable layout. Their presence does not certify another version of GTA or a multiplayer client.

| Folder | Purpose |
| --- | --- |
| ParallelPlanes | Collision snapshots, demand-driven preparation, worker limits, fingerprint checks and registry generation |
| FramePacing | Timing and wait policy for the standalone adapter |
| VisibilityResearch | Sector and visibility preparation |
| RenderingResearch | Shadow edge indexing and owner adapter |
| StreamingProfile | Texture copy and model triangle preparation |
| SimulationResearch | Animation decode experiments |

## Build and validate

Use PowerShell 7, CMake 3.20+, Visual Studio 2022 with the x86 C++ tools and a Windows SDK. From the repository root run

~~~powershell
cmake -S standalone/ParallelPlanes -B build/standalone -G "Visual Studio 17 2022" -A Win32
cmake --build build/standalone --config Release
ctest --test-dir build/standalone -C Release --output-on-failure
~~~

The build produces an experimental Win32 module. The default tests use local fixtures. Two optional tests require an appropriate offline executable as a file input. Configure GTA_TEST_EXE explicitly only on an authorized test machine. Keep stock installations clean. The build does not deploy the module or start a game. Game executables, loaders, archives, saves, asset dumps, machine-specific launchers and live profiles are excluded.

The manifest describes available options and validation restrictions. An entry in the registry does not establish that the work ran, that a result was consumed or that frame time improved. Keep experimental code outside multiplayer installations.
