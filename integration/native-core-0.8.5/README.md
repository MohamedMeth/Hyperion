# Hyperion Native Core 0.8.5

15 December 2026 · experimental Windows x86 source · MTA 1.6 local multiplayer

**The combined development build used 9.78% less main-thread CPU time per update than the prior two-worker configuration.** Application FPS increased 8.20% on this route. Displayed output stayed near 165 frames per second. The official client and Desktop 0.8.1 installer do not contain these changes.

## Two separate implementations

- [Measured world experiment](world/README.md) contains the source patch sequence for the original 1.6 development revision, a repeatable local resource, a correctness test and alternative trial and fixed configurations. The rotating trial ran in multiplayer. The fixed configuration was compiled only.
- [Option A provider proposal](option-a/README.md) separates the polygon algorithm from the client host. It includes six-file diffs for release/1.6.0 and master, a separate C++ provider, interface tests, a future-revision check and a [maintainer discussion draft](option-a/MAINTAINER-REQUEST.md). Both client modules linked with a build-selected provider. A separate test executable exercised the DLL interface. This proposal has no gameplay measurement or approval for public deployment.

Use separate source checkouts for these experiments. Do not stack the two implementations. Desktop, the SDK and the standalone engine are unchanged.

## Matched 1.6 world test

The control used the previous Native Core geometry workers, model-query cache and render cache in the same instrumented executable. It is an incremental baseline. No stock retail comparison was made. The server ran locally with standard development protection, no disabled AC items and no allowed client file exceptions. Full AC compatibility remains unverified.

| Configuration | App FPS | 1% low | P95 ms | P99 ms | Main CPU ms/update | Polygon ms/query |
|---|---:|---:|---:|---:|---:|---:|
| Prior two-worker control | 276.62 | 159.97 | 5.064 | 5.779 | 3.322 | 1.236 |
| Bounded traversal | 264.69 | 165.08 | 5.104 | 5.833 | 3.378 | 1.274 |
| Empty shader lookup rejection | 278.83 | 166.89 | 4.833 | 5.590 | 3.239 | 1.221 |
| Direct polygon worker | 287.48 | 178.77 | 4.533 | 5.133 | 3.190 | 0.820 |
| Serial polygon index | 273.52 | 168.86 | 4.790 | 5.558 | 3.296 | 1.034 |
| Indexed polygon worker | 284.86 | 178.63 | 4.654 | 5.242 | 3.159 | 0.821 |
| Combined | **299.29** | **190.20** | **4.382** | **5.037** | **2.997** | **0.807** |

Combined vs control, 1% lows rose 18.89%, P95 fell 13.46%, P99 fell 12.84% and process CPU time per update fell 7.68%. Main-thread load remained high at 89.38% of one logical CPU versus 91.88%. One control interval exceeded 16.67 ms, compared with zero combined. That is insufficient evidence of a change in rare stutter frequency.

The scene used 4,608 frozen objects, 48 actors, a moving camera, and 200 changes per lap to one 64-sided polygon. Resolution was 2560 by 1440, FX 3, draw distance 100 and server cap 0. A reference lap preceded three rounds of seven ten-second laps in forward, reverse and mixed order. Across 58,688 timed updates, the paired FPS changes were +14.57%, +8.20% and +5.19%. Main CPU per update fell 15.09%, 9.78% and 5.44%. The table compares medians of three laps per mode. One short session with shared caches and two adjacent combined laps cannot isolate run order, thermal drift or every interaction.

### What ran in parallel

The owner copies positions and polygon edges. A worker tests containment while the owner builds the ordered contact list. Before applying an answer, the owner rechecks live position and polygon revision. Late jobs and changed inputs use the original calculation. Callbacks stay on the owner. Each of the three worker-enabled modes used 1,719,300 results in 600 batches with no late batches on this route. The indexed worker reduced elapsed query time by 20.62% relative to serial indexing, including preparation. The index reduced worker callback elapsed time by 66.45% versus the direct worker.

The reference lap compared 576,236 polygon decisions, 9,263,671 traversal entries and 2,984,260 shader checks without a mismatch. Every timed lap produced 60 object entries and 60 exits. Active shader channels still need dedicated validation. Traversal alone reduced its own stage time but regressed median application FPS by 4.31%.

Three extra diagnostic laps were excluded from performance comparisons. A Windows scheduling trace covered 590 of 600 consumed jobs. 589 ran concurrently with the owner on a distinct physical core. Overlap totaled 89.2234 of 89.3502 scheduled worker milliseconds. Peak simultaneous polygon workers was one. An overlay was present during diagnostics. These observations establish overlap, not its independent effect on FPS. The combined polygon worker ran for only about 18 ms in its ten-second trace lap. The full improvement cannot be attributed to parallelism alone.

## Other matched development experiments

Each row uses its own same-session comparison. Do not add percentages across rows or compare absolute frame rates across routes.

| Workload | Reference to candidate | App FPS | Main CPU/update | P99 |
|---|---|---:|---:|---:|
| Streaming | Original list algorithm to fused two-worker path | +12.10% | -9.36% | -10.59% |
| Streaming | Previous Native Core to fused two-worker path | +6.92% | -7.96% | -5.92% |
| Static objects | Streaming pipeline to combined model, geometry and texture changes | +8.08% | -6.98% | -6.11% |
| Moving actors | Pipeline to model cache and worker distance checks | +5.80% | -4.69% | -0.53% |
| 4,608 objects | Two to four jobs | -0.81% | -1.08% | +4.04% |
| 9,216 objects | Two to four jobs | +2.04% | -1.21% | -1.59% |

The smaller scaling test motivated retaining the two-worker control. No single width won consistently. Further work should measure owner-side rendering and post-frame costs on representative scenes before adding jobs.

## Check the numbers

Run `python verify_results.py` in this folder. It checks the [21 lap summaries](world-laps.json) against [per-mode results](results.json), then recomputes changes and [trace coverage](overlap.json). Application FPS uses the reciprocal of mean present interval. The 1% low uses the reciprocal of the mean slowest 1% of intervals. Percentiles use nearest rank. CPU fields are Windows CPU time per engine pulse in milliseconds. Zone, object and restream fields measure elapsed milliseconds. Counts are totals. Only aggregate measurements are public. Raw traces, per-thread identifiers, absolute timestamps, machine paths, local settings and game binaries are excluded.
