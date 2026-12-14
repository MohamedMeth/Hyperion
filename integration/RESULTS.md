# Native integration results · 14 December 2026

## Recommendation

Request a controlled MTA-owned shadow trial. Keep the current official client on stock and leave the installed Desktop unchanged. Do not ship the external process as a gameplay optimizer. Transferring numeric jobs was possible once a test owner existed, but the retail client lacks that owner. Desktop can eventually request policy once per launch. A client change would be required to honor and report it. No proposal has been sent externally.

## What passed

| Offline build | Passed tests |
|---|---:|
| upstream-Debug | 313 |
| upstream-Release | 313 |
| bridge-Debug | 326 |
| bridge-Release | 326 |
| bridge-Release-16 | 327 |
| bridge-Release-observed | 325 |
| bridge-Release-16-observed | 326 |
| session-bridge-Release | 1 |
| session-bridge-Release-16 | 1 |

The separate session runs explicitly exercised the normally disabled inheritance test. Each selected policy 2, took one late-worker fallback and produced the six reference callbacks. This is proof of opt-in and fallback. It gives no evidence of a worker win on those two calls. The other tests exercise the same routed code across many calls.

The current manager and streamer compiled to four Win32 objects from clean staged exports. Compiler warnings numbered four on 1.6 and six on master. The owner settings, loader, graphics and network stack were never run. The source check compared 9,160 archived files with the test snapshot and found no differences. No installation was prepared for multiplayer.

## External host

For the 1.6 decision fixture in the full Release suite, the private host returned 8,192 order positions, an MTA scheduler worker checked them and the owner applied them. The original consumer emitted six matching callbacks. A separate same-pulse test rejected a response before CollectResults, reclaimed the abandoned slot, then accepted only a fresh ticket. The positive case deliberately allowed extra test pulses and unchanged distances. It does not prove a usable hit rate for moving gameplay.

## Direct path and physical cores

Six separate diagnostic runs used twelve changing lists of 8,192 objects each. The routed owner and worker sort intervals had to match the accepted job, use distinct physical core records and pass the dispatch checks described in README. No thread affinity changes were made.

| Original decision code | Pulses | Submitted | Accepted with callbacks | Late | No dispatch | Verified separate-core overlap | Control passes |
|---|---:|---:|---:|---:|---:|---:|---:|
| 1.6 | 72 | 68 | 57 | 11 | 4 | 56 | 6 |
| Master | 72 | 66 | 62 | 4 | 6 | 59 | 6 |

In the full 1.6 observed build, accepted job 2 put owner thread 25584 on physical core 10 and worker 10100 on core 13. Both dispatch counters remained unchanged over 808 overlapping QPC ticks at 10 MHz. Other trials include missed deadlines. See results/overlap.json for the table above. Rebuild and run Overlap.py to generate local logs.

## Matched owner measurements

Six fresh processes per revision ran all four modes on identical synthetic world changes. The order of modes rotates within a frame. Trial order alternates between revisions. Each cell pools 288 measured pulses after six warm-up pulses per process, with exact state and callback checks. Four modes across twelve workloads, six repetitions and two revisions produced 27,648 timed decisions. Medians and P95 below are microseconds per decision, excluding data generation. Cycle changes compare pooled median owner CPU cycles. Negative is lower. Lower runs counts runs in which the per-run median cycles beat stock. It can differ from the pooled median when processor frequency or host load shifts.

Do not extrapolate to FPS. Neither the real distribution of streamer populations nor the proportion of frame time spent here is known. The owner cycle measurement includes route selection. Dispatch samples and wall time can vary with other host work. Worker CPU was not charged as owner CPU. The in-core metrics exclude bypassed stock calls and the routing check. None of the reported timings use those partial counters.

The first trial without routing regressed badly on redistributed ties. A second trial looking at adjacent elements missed that pattern. The current heuristic samples opposite ends. Earlier summaries are in results/before-route and results/adjacent. Motion groups are nearby movement, tied clusters, hash shuffle, and rotating displacement. The last two were added after choosing the new rule.

### 1.6

| Elements | Distribution | Stock | Serial | Adaptive | Routed | P95 stock → routed | Routed vs stock cycles | Lower runs | Used | Bypassed |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 256 | Nearby | 10.2 | 6.8 | 6.8 | 6.9 | 19.4 → 13.0 | -29.5% | 6/6 | 0 | 0 |
| 256 | Tied clusters | 24.5 | 22.15 | 20.75 | 19.55 | 46.6 → 40.7 | -19.1% | 6/6 | 0 | 0 |
| 256 | Hash shuffle | 23.35 | 17.4 | 15.9 | 15.25 | 37.7 → 30.1 | -33.0% | 6/6 | 0 | 0 |
| 256 | Rotating | 12.75 | 13.1 | 11.85 | 11.6 | 26.5 → 23.3 | -7.7% | 6/6 | 0 | 0 |
| 4096 | Nearby | 220.55 | 160.65 | 150.35 | 152.8 | 587.1 → 450.5 | -26.4% | 6/6 | 21 | 0 |
| 4096 | Tied clusters | 247.2 | 334.05 | 310.55 | 256.35 | 709.7 → 639.5 | +3.9% | 2/6 | 3 | 282 |
| 4096 | Hash shuffle | 484.4 | 360.7 | 328.55 | 480.2 | 966.2 → 938.0 | -1.0% | 2/6 | 0 | 288 |
| 4096 | Rotating | 191.25 | 197.15 | 197.35 | 194.55 | 571.0 → 465.5 | +1.8% | 6/6 | 8 | 0 |
| 8192 | Nearby | 474.25 | 388.35 | 379.55 | 360.0 | 1234.8 → 996.2 | -23.7% | 6/6 | 174 | 0 |
| 8192 | Tied clusters | 586.1 | 710.25 | 607.85 | 602.4 | 1580.4 → 1517.6 | +4.7% | 2/6 | 24 | 264 |
| 8192 | Hash shuffle | 1159.55 | 816.6 | 661.6 | 1118.15 | 2640.8 → 2326.1 | -0.4% | 2/6 | 0 | 288 |
| 8192 | Rotating | 410.5 | 403.15 | 396.3 | 394.75 | 1262.4 → 1250.9 | -3.7% | 6/6 | 44 | 0 |

### Master

| Elements | Distribution | Stock | Serial | Adaptive | Routed | P95 stock → routed | Routed vs stock cycles | Lower runs | Used | Bypassed |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 256 | Nearby | 9.4 | 6.3 | 6.2 | 6.3 | 31.0 → 20.2 | -32.3% | 6/6 | 0 | 0 |
| 256 | Tied clusters | 21.5 | 19.1 | 17.25 | 17.15 | 48.3 → 41.9 | -20.1% | 6/6 | 0 | 0 |
| 256 | Hash shuffle | 20.35 | 14.9 | 14.1 | 14.05 | 63.0 → 43.5 | -30.2% | 6/6 | 0 | 0 |
| 256 | Rotating | 17.6 | 15.35 | 15.0 | 14.9 | 28.3 → 26.0 | -15.2% | 6/6 | 0 | 0 |
| 4096 | Nearby | 182.2 | 141.7 | 142.45 | 142.5 | 465.2 → 436.6 | -21.2% | 6/6 | 20 | 0 |
| 4096 | Tied clusters | 232.3 | 312.95 | 292.3 | 238.0 | 557.3 → 563.1 | +2.2% | 1/6 | 3 | 282 |
| 4096 | Hash shuffle | 462.4 | 337.35 | 313.05 | 505.0 | 1004.6 → 997.1 | -0.6% | 1/6 | 0 | 288 |
| 4096 | Rotating | 191.95 | 201.35 | 198.3 | 196.05 | 583.1 → 500.9 | +2.8% | 6/6 | 45 | 0 |
| 8192 | Nearby | 414.85 | 364.65 | 347.8 | 339.35 | 1438.3 → 1177.9 | -19.0% | 6/6 | 79 | 0 |
| 8192 | Tied clusters | 481.9 | 656.0 | 530.4 | 490.85 | 1427.0 → 1383.9 | +1.6% | 1/6 | 21 | 264 |
| 8192 | Hash shuffle | 1174.85 | 817.65 | 766.15 | 1177.85 | 2152.1 → 2151.6 | +1.2% | 1/6 | 0 | 288 |
| 8192 | Rotating | 405.15 | 404.15 | 409.25 | 404.25 | 1060.3 → 1029.5 | -0.8% | 6/6 | 51 | 0 |

## Limits and decision

At 8,192 nearby elements in 1.6, the routed path consumed 174 worker results. Its 23.7% reduction versus stock includes the switch to compact ordering. Relative to the compact serial control the difference was 7.3%. Neither is a pure estimate of thread benefit. At 256 elements no workers dispatched, so any difference there comes from serial work and measurement variation. On shuffled keys the gate passed over an opportunity. Unguarded adaptive took 661.6 µs versus 1,118.15 µs routed at 8,192. On tied clusters the routed path was still 4.7% higher in owner cycles than stock. These findings rule out a universal default based on list size or this sample alone.

The narrowest next step is one approved MTA build measuring live list sizes, stock cost, shadow parity and aggregate publication counts. Keep stock as the default. Require evidence from the actual owner under representative play before enabling any profile. See PROPOSAL.md for acceptance and rollback.

