# MTA polygon provider V1 | local review kit

Use MAINTAINER-REQUEST.md as the issue draft. No submission has been made. This kit contains source, patches, checks and synthetic test logs only. The proof of concept is limited to changing polygon contact queries. It does not port streaming, sorting, renderer caches or the Desktop application.

## What changes

All six files live in Client/mods/deathmatch/logic. Each branch diff combines three changes. Source revisions and expected SHA-256 hashes are in [revisions.json](revisions.json).

| Commit | Files | Purpose |
|---|---|---|
| 1 | MtaPolygonProviderV1.h and CPolygonQueryExecutor.h, new | Versioned x86 C calling contract, manager-owned job, deadline, verification and shutdown |
| 2 | CClientColPolygon.h and CClientColPolygon.cpp | Count geometry changes from six mutating entry points, including floor and ceiling |
| 3 | CClientColManager.h and CClientColManager.cpp | Choose the build binding, copy positions and outline, dispatch before building the map and resolve right before each callback |

The provider is separate in provider/HyperionPolygon.cpp. It reuses Hyperion's 32-band edge index. The host sends a bounded snapshot of 16 to 1024 vertices, with 384 to 32768 query candidates and at least 384 valid object positions. The return is one byte per position. There are no live entity, renderer, network or game-state pointers in the interface. No provider call occurs on the update thread except the version table getter at initialization. There is one slot per manager, not a new pool per object. An outstanding late task owns its buffers until completion. A nested query cannot reuse a held lease. The client checks the current revision and coordinates before it consumes any position result.

## Trust and lifecycle

Source selection belongs to MTA. In this prototype a build-time macro and a linked symbol provide the binding. The provider is not a runtime drop-in for MTA. In-process code is trusted code. A C ABI does not sandbox it. Size and version negotiation, count checks and sentinel bytes cannot authenticate a binary or prove an answer correct. A structurally invalid response detected at collection retires this provider for the manager. In verify mode any disagreement retires the provider and stock answers always win. A provider returning valid but incorrect bits in enabled mode can change behavior. A hanging provider can stall shutdown. Do not approve enabled mode until review and fault testing address these risks.

The optional process preference MTA_POLYGON_PROVIDER_MODE is read once per manager. Only exact lower-case verify and enabled are recognized, all other values are off. It cannot supply a filename, code, provider identity or authority. Without the macro there is no provider. Verify launcher inheritance and any existing-instance behavior before adopting a preference for Desktop. No preference has been written globally. Production should expose a supported user setting and actual activity counters if approved. The prototype keeps metrics in CPolygonQueryExecutor::GetMetrics for development checks. It does not expose a live Desktop API.

Independent binary delivery would need MTA to supply a trusted binding with an official review, distribution, version and revocation policy. MTA would keep that provider resident until workers drain. V1 intentionally has no general loader, DLL search, signing exception or network handshake. The test DLL is only for an isolated contract executable. The linked candidate requires a new client build when the provider changes. Receiving public updates without those rebuilds is a request to maintainers, not a shipped feature.

## Reproduction

Use a disposable source checkout from https://github.com/multitheftauto/mtasa-blue at the matching SHA and a Win32 x86 Visual Studio developer PowerShell. The series named release-1.6 targets release/1.6.0. Master is a separate forward port. Never combine them. Set the paths below to the extracted kit and matching checkout.

    $kit = (Resolve-Path .).Path
    $tree = 'PATH_TO_CLEAN_CHECKOUT'
    $series = 'release-1.6'
    python "$kit\CheckRevision.py" $tree $series HEAD
    git -C $tree apply --check "$kit\patches\$series.diff"
    git -C $tree apply "$kit\patches\$series.diff"
    $output = Join-Path $kit "validation-$series"
    & "$kit\Test.ps1" $tree $output
    & "$kit\Owner.ps1" $tree $output

For upstream submission include motivation, review constraints, and exact tests and limitations in the commit descriptions. Avoid forwarding local binaries.

Generate the normal MTA project files. A normal build has no provider dependency. For the isolated opt-in development link, add MTA_WITH_POLYGON_PROVIDER_V1 to the Client Deathmatch project defines and the absolute path of the generated HyperionPolygon.lib to its linker inputs. Build Client Deathmatch in Nightly Win32. No server, GTA, anti-cheat or network component patch is included. Follow the project's supported toolchain on its target branch.

The local machine had VS 2022 v143, legacy DirectX SDK and Premake vs2022. The release build linked directly. On master the installed MSBuild rejected stdcpp23, then compilation hit an incomplete CBikeHandlingEntry type in MTA's precompiled header. We used the included tests/latest.targets through ForceImportBeforeCppTargets and temporarily applied tests/v143-local-only.patch on master to provide the missing headers. That workaround was reversed and is excluded from the six-file commits. This is a local compatibility build, not a clean CI build on the official newer toolchain.

## Validation and release gate

The unmodified provider and the same ABI header compiled for both targets with /W4 /WX. Each static and DLL contract run made 463,318 comparisons against a separate crossing calculation. Additional tests include version mismatch, no provider, delayed completion, nested submission, moved positions, geometry revisions, malformed results, disagreement in verify mode and shutdown. Owner.ps1 extracts actual manager selection and query methods into an x86 fixture. Per branch it runs 240 batches with no binding and 240 with a binding. Synthetic entities, event handlers and spatial queries are doubles. Timing-dependent counters vary. See [test counts](test-counts.json) for submissions, misses and consumed counts. Some tasks finished too late. No benchmark claim is made.

Both branch diffs reproduced the six expected source files. CheckRevision.py can be run for a proposed future commit with a clean Git checkout. It checks forward and reverse application without changing the checkout. Any unexpected result requires review. A clean application does not validate behavior. Re-run both test scripts, build the official target, inspect all mutation sites and contact callback differences, then run a production-equivalent approved private trial. Fail closed on unsupported versions. Preserve stock behavior whenever authorization or result validity is uncertain. Stop on any integrity rejection. A genuine deployment needs MTA approval. No installation or game launch is part of this kit.
