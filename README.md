<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="Hyperion.Desktop/Assets/hyperion-logo-dark.png">
    <img src="Hyperion.Desktop/Assets/hyperion-logo-light.png" alt="Hyperion" width="260">
  </picture>
</p>

# Hyperion

## Native Core 0.8.5 · experimental source

[Results and source](integration/native-core-0.8.5/README.md) · [MTA provider proposal](integration/native-core-0.8.5/option-a/README.md) · [Release history](CHANGELOG.md)

In a matched MTA 1.6 development scene, the combined configuration reduced main-thread CPU per update by **9.78%** and P99 frame time by **12.84%** against the previous two-worker configuration. Application FPS rose from 276.62 to 299.29. Displayed output remained near 165 FPS. The provider proposal was tested separately outside gameplay. These results do not apply to the official client or Desktop installer.

## Hyperion Desktop 0.8.1

Measure game frame pacing on Windows, inspect individual threads and compare reversible scheduling preferences. Hyperion supports external monitoring of **GTA San Andreas** and **Multi Theft Auto**. The experimental engine work is available separately as source.

**[Download the Windows x64 installer](https://github.com/MohamedMeth/Hyperion/raw/refs/heads/main/downloads/Hyperion-0.8.1-win-x64.msi)** · [SHA-256](downloads/Hyperion-0.8.1-win-x64.msi.sha256) · [User guide](docs/USER-GUIDE.md) · [Build from source](docs/BUILD.md) · [Test results](docs/MEASUREMENTS.md)

> **Native Core is inactive in official MTA.** The MSI installs Desktop and its monitoring tools. It includes no game modifications, multiplayer modules or replacement clients. Our matched live run found no repeatable FPS gain from the tested Windows setting.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/hyperion-dark.png">
  <img src="docs/hyperion-light.png" alt="Windows controls page with CPU and RAM safeguards, manual options and stock restoration">
</picture>

### Start in stock mode

1. Install the [Microsoft .NET 8 Desktop Runtime, x64](https://dotnet.microsoft.com/en-us/download/dotnet/8.0) on Windows 10 or 11. Check the [installer checksum](downloads/Hyperion-0.8.1-win-x64.msi.sha256) before running the unsigned MSI.
2. Open **Hyperion Desktop** from Start. Select your installation on **Engine** and choose **Monitor Running Game**. Desktop works without a server resource.
3. Watch FPS, frame intervals, CPU, GPU, memory and thread data. Missing measurements stay unavailable.
4. To test one change, use **Windows controls**, then **Benchmarks → Run matched test**. Keep the same foreground view throughout. Choose **Restore stock** to undo overrides.

## What is included

| Component | Status | Entry point |
| --- | --- | --- |
| WPF desktop and monitoring library | Windows x64, .NET 8. Eight pages, light and dark themes, profiles, history, exports and recovery. | [Desktop](Hyperion.Desktop) · [Monitor](Hyperion.Monitor) |
| Installer | Framework-dependent per-user MSI, Start menu shortcut and uninstall entry. | [Packaging](packaging) · [MSI file](downloads/Hyperion-0.8.1-win-x64.msi) |
| Native runtime | C++20 scheduler, CPU topology support and correctness tests. | [Native](native) |
| Standalone engine research | Offline Win32 source for the R2 development line. Kept outside the MSI. | [Standalone](standalone) |
| MTA integration | Client-owned streaming proposal, rendering alternative, external bridge experiment, original decision functions and offline tests. | [Integration](integration) · [Proposal](integration/PROPOSAL.md) |
| Checksum experiment | Isolated runtime and checksum checks. No deployed client integration. | [Checksum sources](mta) |

## How to interpret the results

A worker has to deliver useful output before the owner needs it. The offline experiment checks order, publication, callbacks, late fallback and execution on different physical cores. Some workloads improved and others regressed. Server-owned resource results, original-client monitoring and offline engine timings answer different questions. See [measurements and limitations](docs/MEASUREMENTS.md) before quoting any numbers.

## Documentation

- [Installation, controls, recovery, privacy and troubleshooting](docs/USER-GUIDE.md)
- [Architecture and ownership boundaries](docs/ARCHITECTURE.md)
- [Windows build, tests and MSI verification](docs/BUILD.md)
- [Native integration tests and reproduction](integration/README.md)
- [Release notes](CHANGELOG.md) · [Contributing](CONTRIBUTING.md) · [Security](SECURITY.md)

## License and scope

Hyperion is distributed under [GNU GPL version 3](LICENSE). See [third-party notices](THIRD_PARTY.md) for MTA, MinHook, Intel PresentMon and test dependencies. No GTA installation, game data, map assets, account information or proprietary multiplayer networking binaries are included. This independent project is unaffiliated with Rockstar Games, Take-Two Interactive or the Multi Theft Auto team.

