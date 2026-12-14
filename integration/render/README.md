# D3D9 stream-size contribution candidate

Use 64cb8b3a.patch or dbd06997.patch from this directory for the exact matching revision. These are independent alternatives to the streaming patches. Test separately on a clean development checkout.

## Owner and lifetime

The client-core D3D9 device proxy reads the integer hyperion_render_cache once during construction on the MTA main thread before registration. Only 1 and 2 activate a cache. All other values and unavailable configuration retain ordinary descriptor reads. Recreate the development client for a different mode.

* 0 retains upstream descriptor lookup on every draw and installs no cache pointer.
* 1 queries the real descriptor even on a hit, compares the size field used by the draw guard, always consumes the authoritative result, and permanently retires this device's cache on the first mismatch.
* 2 consumes an earlier successful descriptor size for the same live real buffer. It issues no descriptor read on a hit, so a zero mismatch count in mode 2 cannot establish parity. Validate mode 1 first.

Binding is admitted only on a successful tracked SetStreamSource where MTA still holds the matching AddRef through ReplaceInterface. An unwrapped vertex buffer's reference forwards to its original. No extra references, driver metadata, GPU commands or worker-side calls are introduced. A tracked replacement clears its entry before Release. Unbinding, suspended tracking, failed binds, reset attempts, and release invalidate entries. A foreign owner retires the cache before changing a binding. Entries cannot cross proxy lifetime. The guard still reads the actual stream, stride and byte offset each draw, including after raw-device or state-block changes. It only uses a cached size if this device and the live buffer identity match. Existing primitive bounds math and draw order are unchanged.

Both pins ignore failed GetDesc and read an uninitialized size in the original draw guard. That case lacks deterministic upstream behavior. Mode 0 leaves the original fallback untouched. When an enabled read fails, clear the entry, release the stream reference and skip the unsafe draw via the existing false return. A hit in mode 2 does not make a driver call and cannot detect a hypothetical driver failure. This difference requires maintainer review.

## Evidence needed

WriteDebugEvent appends lines beginning with Hyperion render mode= to mta/logs/logfile.txt at enabled initialization, every 300 owner Presents, immediately on mismatch and on owner destruction. Counters are cumulative per proxy. Compare deltas for hits, misses, compared, mismatch, avoided, failures and invalidations. Each completed shadow hit should increment compared and leave avoided at zero. Only avoided in mode 2 counts actual skipped descriptor reads. Disabled indicates retirement. Stock has no per-proxy telemetry.

On an authorized local development client, compare identical captures across all three startup configurations with mixed direct and indexed draws, different offsets and strides, shader/state-block restoration, unbind/rebind, device loss and reset. Inspect for failures, changed visible geometry, driver faults, and lifecycle regressions. Require demonstrated shadow hits, zero mismatches and observed mode 2 avoided reads before measuring any potential owner-thread cost reduction. GetStreamSource, driver submission and the rest of the render pipeline remain synchronous. This implementation alone establishes no FPS improvement or live compatibility.

## Reproduction

From a clean development source export at the matching commit, run git apply --check with the absolute path of the selected rendering patch. Follow the upstream Windows development build process for Client Core. No game binaries are supplied.
