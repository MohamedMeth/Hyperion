# Hyperion Desktop 0.8.1 user guide

Hyperion is a Windows x64 monitor with optional, reversible Windows controls. You can use it with a normal GTA San Andreas or MTA installation. No server configuration is needed for Desktop. Native Core remains inactive in retail MTA. No game, server resource, development client, or experimental engine module is installed.

## Install and start

1. Use a Windows 10 or 11 x64 machine with the [.NET 8 Desktop Runtime for x64](https://dotnet.microsoft.com/en-us/download/dotnet/8.0). The console-only runtime does not provide WPF. With PowerShell, check that dotnet --list-runtimes includes Microsoft.WindowsDesktop.App 8.x.
2. Get Hyperion-0.8.1-win-x64.msi and its companion SHA-256 file from the same trusted release. Run Get-FileHash on the MSI and compare all 64 hexadecimal digits. These builds are unsigned. A matching checksum checks file consistency. It does not establish the publisher's identity. Follow Windows and organizational security policies.
3. Exit older instances, including the tray icon. Run the MSI and open **Hyperion Desktop** from Start. Installation is per user under %LOCALAPPDATA%\Programs\Hyperion Desktop. A separate portable or experimental installation can share user settings. Run one copy at a time.
4. Under **Engine**, select the correct installation. Use **Monitor Running Game** for a game you already started or **Launch & Monitor** to launch the original. **Launch Original** just opens the game. Start with stock controls. No need to change Windows preferences to collect measurements.

## The eight pages

| Page | What to do |
| --- | --- |
| Overview | Check the selected target, attachment state and current session. |
| Performance | Watch presentation timing and system pressure. Missing counters remain unavailable. |
| Engine | Choose a game, start or stop monitoring, export the session and manage local profiles. |
| Processes | Look at individual threads and processor load. A busy thread can include waiting loops, driver work and game logic. |
| Windows controls | Stage a policy, apply it or restore stock. |
| Benchmarks | Record a matched test, inspect history, select comparable runs and export the comparison. |
| Diagnostics | Check rejected settings, restoration warnings and the native capability status. Review exports before sharing. |
| Settings | Change appearance and preferences. Restore stock defaults to reset the control choices. |

## Choosing controls

**Stage automatic** selects CPU and RAM safeguards. **Apply selection** activates them for the monitored process or arms the next attachment. Loading a profile only stages it. App startup begins in stock mode. You can duplicate, rename, export and import Desktop profiles. Processor-specific selections may fail validation on another machine. Recreate the CPU selection if the topology changes.

- Under sustained system CPU load, three samples at or above 80% lower Hyperion's own priority. Five at or below 65% release that change.
- RAM pressure defaults to 85% and accepts 60–95%. It reduces sampling frequency and limits the retained table to 120 rows. It releases after pressure falls five percentage points. Frame capture continues.
- You can prefer efficiency cores for Hyperion on supported hardware. Game CPU sets can prefer an eligible group or a manual list. They respect existing Windows constraints. Increasing thread count does not prove faster work.
- High game priority can starve other tasks. The power overlay and Game Mode can affect other programs. Test one change at a time. Use Diagnostics to see whether a request changed anything. Leave settings at stock if evidence is inconclusive.

## Measuring a change

Run a warm-up first. Keep the same client, server, graphics, route, population, camera, frame cap, capture settings and foreground focus. Begin with stock, stage one candidate, then select **Benchmarks → Run matched test**. Allow roughly 150 seconds. The sequence is stock A1, candidate B1, candidate B2, stock A2. A gap or lost focus can restart a part. Check both pairs and reject comparisons if conditions changed. This baseline includes Hyperion's monitoring overhead. For the cost of monitoring itself, a separate independently captured stock run is needed.

- FPS measures application presents. It may differ from display refresh. The 1% low reflects the slowest 1% of intervals.
- P95 and P99 show the interval at or below which 95% and 99% of frames land. Lower is better. Stutter counters use 33.33 and 50 ms thresholds.
- Thread CPU of 100% represents one logical processor. Per-processor counters include other applications. The window thread is a proxy for main-thread demand. GPU shows the busiest observed engine for the target PID.
- Live history requires at least 100 intervals and 90% timing coverage. Matched windows require 28–34 seconds and 95–101% coverage. The history retains 50 summaries.

## Recovery, updates and privacy

**Restore stock**, **Stop**, game exit or exiting Hyperion releases its overrides. Stop monitoring leaves the game open. If the program crashes, reopen it under the same Windows account and check Diagnostics before applying new changes. Recovery journals help restore settings and avoid overwriting newer changes by others. Keep journals until recovery is confirmed. In tray mode closing the window may leave the process running.

User data lives under %LOCALAPPDATA%\Hyperion. Settings, profiles, history, recovery records and sessions are separate from installed files. Individual raw captures are capped at 256 MiB. Review paths, process identifiers and timestamps before sharing a report. Close monitoring before archiving old session folders. Do not publish raw sessions, dumps, game files or server logs.

To update, restore stock, exit, then run a newer verified installer. To uninstall, restore stock, exit and use Windows Settings → Apps → Installed apps → Hyperion Desktop. User data stays separate. For rollback, uninstall the newer build first and reinstall the prior trusted version. Keep a backup of profiles and history before changing versions.

## Troubleshooting

| Symptom | Check |
| --- | --- |
| Cannot start | Install the x64 Windows Desktop Runtime for .NET 8. |
| FPS missing | Verify the bundled PresentMon file, Windows ETW permissions, capture conflicts and selected PID. Do not weaken protection settings. |
| No GPU values | GPU performance counters or a matching engine instance may be unavailable. |
| No change after Apply | Check the process, active policy, hardware eligibility and pressure thresholds. |
| Native Core inactive | Expected on official MTA. The offline integration proposal is separate. |
| Restore warning | Exit monitoring, reopen Hyperion, inspect Diagnostics and keep recovery files until resolved. |
