# What the measurements establish

The following are development results from individual sessions. They do not provide a universal frame-rate estimate. Test the specific build, location, workload and hardware you care about.

## Native Core 0.8.5 on the development client

The [matched 1.6 results](../integration/native-core-0.8.5/README.md) cover client-side work on a scripted multiplayer route. The previous two-worker configuration is the control. The provider interface has separate contract tests. Neither result measures the public installer on a retail server.

## Desktop on the official client

One live MTA 1.6 ABBA session used identical external monitoring in all windows. The candidate narrowed Desktop's existing efficiency-core placement. The game retained its starting scheduling configuration.

| A1 stock | B1 candidate | B2 candidate | A2 stock |
| ---: | ---: | ---: | ---: |
| 108.02 FPS | 99.63 FPS | 102.74 FPS | 65.08 FPS |

The paired results went in opposite directions. The underlying thread workload changed between the two candidate windows. The initial thread consumed about 92.99% of one logical CPU in stock and 93.20% in the candidate. Keep stock as the default. No reliable gain was established.

A previous standalone measurement labelled BenchStock reported 115.65 FPS inside an instrumented test copy. That number is unsuitable as an untouched installation baseline. Never compare standalone GTA against MTA when calculating an improvement.

## Local server workload

The installed client completed a separate 34-stage loopback resource trial. All 256 asynchronous texture results were used with zero missed batches and no fallback. Spatial checks agreed on the draw count and checksum. These operations were owned by the cooperating resource. Its presence changes the workload. This trial did not activate the external Native Core.

| Resource comparison | Control | Candidate |
| --- | ---: | ---: |
| Compressed raw pixels, synchronous vs two asynchronous slots | 148.82 FPS | 220.15 FPS |
| Linear search vs indexed overlay | 177.70 FPS | 266.10 FPS |
| City flyover without and with prefetch | 304.09 FPS | 297.19 FPS |

The direct pixel path reached 250.87 FPS and the resident path reached 278.02 FPS on the same resource fixture. Avoiding unnecessary work can help more than adding concurrency. Asset format changes, upload work and caching must be separated from thread effects. The flyover provides no evidence for enabling speculative requests by default.

## Offline native decision tests

The fixture runs original streamer functions on simulated objects. Across six observed runs of the 1.6 decision code, 68 jobs were submitted, 57 were accepted with callbacks, 11 were late and 56 accepted jobs met the distinct-core overlap checks. Four pulses did not dispatch. The test target is separate from a game client.

At 8,192 nearby elements, routed ordering reduced median owner cycles by 23.7% against the stock decision and 7.3% against compact serial. At the same size with tied clusters it increased owner cycles by 4.7% against stock. Neither number is an FPS figure. See [decision results](../integration/RESULTS.md), [per-run data](../integration/results/repeated.json) and [overlap counts](../integration/results/overlap.json).

## Reporting a result

Record the exact commit, build architecture, game version, driver, core topology, frame cap, graphics, route, camera, sample duration and number of independent sessions. Keep instrumentation constant. Separate total frame time, owner CPU, helper CPU, accepted jobs, late work, memory and missed deadlines. Report adverse cases and failed runs. Redact usernames, installation paths, chat, server addresses, device identifiers and player information. Raw private traces are intentionally excluded.
