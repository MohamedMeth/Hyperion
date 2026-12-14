# Release history

## 0.8.1 · 14 December 2026

First public source snapshot of the Desktop 0.8.1 development line.

- Eight-page Windows desktop with live frame and hardware telemetry, profiles, ABBA comparisons, export and recovery.
- Per-user x64 WiX installer built from the archived Desktop sources, with an explicit .NET 8 Desktop Runtime dependency.
- C++20 scheduling library and checksum tests.
- Separate R2 standalone source and offline MTA integration proposals with measured results and limitations.

The public packaging replaces the old self-contained desktop plus separate CLI layout. The monitor is a library. Historical local release selectors, private test data, game installations and legacy installers are excluded. The installer does not turn on native MTA functionality.

Validation covered five telemetry test groups, 28 Windows checks, two runtime tests and six standalone fixture tests. MSI extraction matched nine build inputs. A clean-machine MSI installation and uninstall were not exercised as part of this packaging pass.
