# Hyperion native integration experiment

See [Native Core 0.8.5](native-core-0.8.5/README.md) for the later 1.6 world-query experiment and provider proposal. The original offline experiment is documented below.

This package is for local development review. No game launcher, replacement client, installer, server, injector or Desktop update is included. Test programs never attach to a game. Keep the files outside both installations. Only source and summary evidence are provided here. Build the offline programs locally.

## Decision

Use the in-client ordering path for a maintainer trial. Keep Desktop out of individual jobs. The optional connection is a fixed launch preference with the client in charge. The independent bridge worked in a test host but requires a participating owner and introduces an extra result deadline. It cannot connect itself to the official client.

We checked the [fixed client module](https://github.com/multitheftauto/mtasa-blue/blob/dbd06997a90738adfbfc035be1cc88a012e17fce/Client/core/CModManager.cpp#L145-L160), [running-instance connection handler](https://github.com/multitheftauto/mtasa-blue/blob/dbd06997a90738adfbfc035be1cc88a012e17fce/Client/core/CMessageLoopHook.cpp#L257-L271), [server module loader](https://github.com/multitheftauto/mtasa-blue/blob/dbd06997a90738adfbfc035be1cc88a012e17fce/Server/mods/deathmatch/logic/CMainConfig.cpp#L664-L676) and built-in streaming controls. None exposed an external engine-work producer or a publication point. Client Lua resources require server participation. Existing async settings control MTA's own operations. The [1.6 pulse](https://github.com/multitheftauto/mtasa-blue/blob/64cb8b3af1faccc33c470be024b9221f5ea2e5a5/Client/mods/deathmatch/logic/CClientGame.cpp#L1486-L1492) and [master pulse](https://github.com/multitheftauto/mtasa-blue/blob/dbd06997a90738adfbfc035be1cc88a012e17fce/Client/mods/deathmatch/logic/CClientGame.cpp#L1505-L1511) both update streamers before collecting async results. A result first delivered there cannot supply the just-finished decision. See PROPOSAL.md for the smallest proposed upstream change.

## What ran

The offline host is the upstream [Tests_Client build target](https://github.com/multitheftauto/mtasa-blue/blob/dbd06997a90738adfbfc035be1cc88a012e17fce/.github/workflows/tests.yml) at dbd06997a90738adfbfc035be1cc88a012e17fce with externally compiled test files. The 16 suffix selects original functions extracted from 64cb8b3af1faccc33c470be024b9221f5ea2e5a5. It does not select a separate 1.6 test runner. Both use the master test scheduler. Hash checks lock the original streamers and Native Core. The tested SetExpDistances, CompareExpDistance and Restream bodies come from the applicable upstream source. A 1.6 test also extracts OnEnterSector and compares it with a copy using the candidate sort. These fixtures simulate camera distances, actors, timers, sectors, callbacks, references and occupancy. There are no real network packets, GPU calls, real world or game frames.

The external alternative uses a private, unnamed one-slot mapping, inherited handle allowlist, versioned count, generation and ticket, separate events and a parent lifetime handle. The child receives numeric keys and returns ordinals. Native ordering runs in the child. MTA's scheduler checks exact stable permutation on a private copy. The owner accepts only an unchanged, valid snapshot at the decision boundary. The fixture supplies the generation. A real owner must advance it for changes in identities, order or lifetime. Late, superseded, malformed, oversized, wrong-owner and missing-host paths decline publication. Tests cover destruction and process exit. Only harness startup, advancing synthetic pulses and teardown wait. IPC timings include deliberate test driver sleeps. The host is a local prototype and lacks a production watchdog or trust negotiation.

The direct alternative shares no live objects with workers. The session test launches a fresh Tests_Client process with a process-only preference. One separate test marked DISABLED in normal GoogleTest output is explicitly selected by CheckSession.ps1 so ordinary runs cannot accidentally exercise an inherited request. It checks local consent, the resolved policy and exact callbacks. A late worker can legitimately yield a correct stock-equivalent result with zero published jobs.

## Reproduce offline

Run the following commands from the integration directory after completing the source rebuild below. Use PowerShell 7 and Windows x86 runtime dependencies. No running game or administrator prompt is needed.

    .\bin\bridge-Release-16\Tests_Client.exe --gtest_filter=Hyperion*
    .\CheckSession.ps1
    .\CheckSession.ps1 -Label bridge-Release
    py -3 Overlap.py
    py -3 Repeat.py

For a source rebuild use a fresh directory with Git, VS 2022 C++ x86 tooling and an mtasa-blue repository containing the pinned revision. Prepare exports tracked files into the empty upstream folder. It runs the upstream generator. The MSBuild overlay adds test translation units only to Tests_Client and selects stdcpplatest with v143. Run builds sequentially because generated fixtures share one build directory. Keep a copy of the results before rerunning.

    .\prepare.ps1 -Repository <local-mtasa-blue-repo>
    .\Build.ps1 -Baseline
    .\Build.ps1 -Baseline -Release
    .\Build.ps1
    .\Build.ps1 -Release -Stable16
    .\Build.ps1 -Release -Stable16 -Observe
    .\Build.ps1 -Release
    .\Build.ps1 -Release -Observe
    py -3 Results.py

For separate candidate object checks use CheckCandidate.ps1 -Repository <repo> -DxSdk <legacy-DXSDK> with and without -Stable16. It exports to fresh staging directories under build, checks the exact Git blobs, applies only the matching proposal there and compiles CClientManager.cpp and CClientStreamer.cpp. The master compatibility compile uses v143 and five forced includes for handling types. This does not certify the official v145 build. The touched setting in CClientVariables.cpp retains the existing default from the earlier linked stream patch. The current proposal was checked at object level and in the test target. No claim of a fully linked game client is made. Verify.py compares the source archive against upstream and hashes the owner objects after both candidate checks.

## Reading evidence

See RESULTS.md, results/repeated.json, results/overlap.json and locally generated logs. Motion 0 perturbs nearby distances, 1 redistributes tied clusters, 2 uses a deterministic hash to reshuffle, and 3 displaces a rotating subset. These are test distributions with unknown prevalence in gameplay. Modes in the replay logs are 0 stock, 1 serial, 2 unguarded adaptive and 3 routed adaptive. These are fixture indices only. The API mode numbers are documented in PROPOSAL.md.

The timed owner interval includes distance refresh, sorting, relinking, fallback and Restream. It excludes test world generation, comparison and printing. CPU cycle counts measure the owner thread. They do not measure total CPU cost or elapsed game frame time. The separate observed build wraps just the two sorts with Windows [dispatch counters](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-enablethreadprofiling), processor samples, QPC and [physical topology](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getlogicalprocessorinformationex). It checks the sleep control, accepted job ID, matching worker and owner threads, enclosing timestamps, unchanged dispatch counters, fixed processor IDs and non-sibling core records. This is evidence of overlapping scheduled work in the fixture. It cannot exclude hardware interrupts or establish instruction-by-instruction concurrency. The observer changes scheduling costs, so its timings are excluded from performance comparisons.

Code derived from MTA is covered by the included LICENSE. See notices for dependencies. Upstream source is identified by full Git commit above. Local review only.

