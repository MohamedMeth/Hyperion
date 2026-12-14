# Architecture and ownership

## Desktop

~~~mermaid
flowchart LR
    User[Windows controls] --> Plan[Staged profile]
    Plan --> Apply[Explicit apply]
    Apply --> Lease[Windows settings and recovery journal]
    Lease --> Restore[Restore on stop or recovery]
    Process[Selected process] --> Counters[CPU, memory and GPU counters]
    Present[PresentMon] --> Frames[Frame interval parser]
    Counters --> Session[Local session]
    Frames --> Session
    Session --> Views[Charts and exports]
    Session --> Pairs[Matched benchmark history]
~~~

The WPF shell in Hyperion.Desktop selects a process via Hyperion.Monitor. GameInstallation handles discovery. GameSession owns process tracking. ProcessSampler and the logical CPU and GPU samplers collect separate counters. FrameReader uses the PresentMon CSV columns and process identity. SessionTelemetry partitions samples and frame records by time. BenchmarkHistory stores local summaries. See [the user guide](USER-GUIDE.md) for intervals and storage limits.

Policy and Profiles separate a staged plan from the active controls. HybridExecutionEngine and ProcessorPlacementLease record the previous values. PriorityRecovery, ProcessorPlacementRecovery and WindowsPowerRecovery handle interrupted sessions. The safe operating rule is to preserve changes made later by somebody else. A failed restore stays visible in Diagnostics.

Checking the hashes of the installed MTA client and renderer classifies a reviewed pair. A hash alone cannot enable an optimization. CheckNative reports inactive for the reviewed pair and unknown pairs. There is no developer-module installer in Desktop.

## Native runtime

The C++ scheduler accepts one task graph at a time. A task declares its dependencies and receives a stop token. The caller retains the graph and callback captures until run returns. Completion, cancellation, timeout and task failure are separate outcomes. Running tasks drain before the owning call returns. Use this API for bounded batches outside a time-critical game callback.

Standalone research uses tightly scoped owner adapters. They retain engine state, publish only validated results and preserve the original path for work that cannot finish in time. The experimental MTA ordering path has different timing requirements. It uses a bounded thread-pool task with a same-call deadline. The general batch scheduler and the MTA sorter are distinct implementations.

## MTA experiments

| Route | Producer and consumer | What it establishes |
| --- | --- | --- |
| Desktop | Windows process and presentation counters | External observation and reversible settings |
| Local resource experiments | A cooperating test resource submits and uses its own results | MTA's built-in async functions can help some resource workloads |
| External bridge fixture | Offline test owner exchanges numeric keys and ordinals with NativeCoreHost | A participating owner can validate, reject and apply ordered results |
| Direct proposal | A development streamer orders live nodes before Restream | Original consumer code can use validated worker results on test doubles |
| Render proposal | A development D3D9 owner tracks resource lifetimes and descriptor sizes | A source-level candidate requiring device and runtime validation |

### The publication boundary

The original streamer refreshes distances, sorts and immediately decides what to stream. MTA collects scheduler callbacks later in the pulse. An external process cannot make that earlier decision accept a late reply. A valid IPC ticket also needs a current generation, identical inputs and stable ordinal ordering. The fixture drops stale results and waits only for test startup or teardown.

The direct implementation keeps object access, node relinking and callbacks with the owner. A helper sorts a private key prefix while the owner handles the suffix. A late prefix is recomputed. An opt-in experimental launcher preference requests a policy from a development owner that explicitly supports it. The official client has no such consumer in the tested build. The test launcher and stock Desktop never negotiate native jobs with retail MTA.

See [the upstream proposal](../integration/PROPOSAL.md) for control values, sampling limits and review gates. The independent [render proposal](../integration/render/README.md) should be evaluated separately.
