# Reproducing the Native Core world test

Start from MTA 1.6 source revision 64cb8b3af1faccc33c470be024b9221f5ea2e5a5, LF checkout. Apply in order using git apply.

1. baseline-native.patch
2. msvc.patch
3. native-pipeline.patch
4. hotpaths.patch
5. fixed-policy.patch
6. worker-scaling.patch
7. fixed-manager.patch
8. world.patch
9. Exactly one of trial-world.patch or fixed-world.patch.

Use the supplied client build_overrides.h in Shared and server-overrides.h as build_overrides.h for the separate matching 1.6 server. Generate VS 2022 projects with utils/premake5.exe vs2022, build v143 Nightly Win32 with legacy DX SDK, Client Core, Game SA and Client Deathmatch. Use official compatible development dependencies. Proprietary game files, credentials and system traces are excluded. This is only for isolated loopback development. Keep the normal development integrity checks active. Stop immediately at any rejection.

## Test build

Use a fresh local server with the hyperion_probe resource containing meta.xml, route.lua and server.lua. Bind game and HTTP listeners to loopback only. Do not advertise. Keep hyperion_stream_order=8, hyperion_render_cache=2 and hyperion_texture_usage=0. The trial manager alone starts rotating policies when it observes at least 4608 objects. After the ready message, start PresentMon v1 metrics with QPC timestamps for this client and create an empty fly.flag in the fresh resource folder. Keep the client foreground until finished. Check focus, completion, AC status and event counts. The first lap is reference verification, then 21 ten-second laps across three rounds, then three diagnostic laps. An optional private WPR CPU.verbose trace covers the last laps only. Raw traces are system-wide and must stay private.

Run python ../verify_results.py from this directory to check the published aggregate comparisons. Per-lap inputs are owner and process CPU from Windows thread and process times, divided by engine pulses. All other stage times including polygon total are elapsed times. The polygon timer covers preparation, contact map construction, result checks and callbacks after the spatial query and before map destruction. Copy time includes preparing polygon data and worker dispatch, or building the index for serial mode. Application FPS is 1000 divided by mean present interval, low is the reciprocal of the mean slowest 1% in seconds, P95 and P99 are nearest rank. Displayed rate uses non-dropped presents divided by lap duration. Summary metrics use medians of three laps, counters are sums. Deltas are percentages vs the same round's control. Raw CPU, scheduling and presentation traces are excluded from the public repository. To repeat the numeric test in a VS x86 developer shell, compile world_test.cpp with /O2 /W4 /MT /EHsc /std:c++17 /DNOMINMAX and include Client/mods/deathmatch/logic. Run the resulting executable.

## Fixed build

Use a separate development copy only. Use the generated client, core and game modules in the separate build output. Keep hyperion_stream_order=11 for the existing two-worker baseline. Set hyperion_world before launch, then restart the isolated client. Zero retains baseline processing. Add bit 1 for bounded traversal, 2 for indexed polygon checks, 4 for shader fast rejection, 8 for a single asynchronous polygon job. 10 is the indexed worker and 15 is all three paths. 143 validates predictions against original decisions. Set the value back to zero to disable these additions. The renderer reads its flag each world texture pulse, independently of the streaming option. The other two settings are frozen per manager. Restore the previous development DLLs for an exact binary rollback. No retail installation steps apply.
