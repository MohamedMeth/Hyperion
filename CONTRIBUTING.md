# Contributing

Start with [the build guide](docs/BUILD.md). Open a focused issue for a reproducible bug or propose one change per pull request. Describe the affected component, expected and observed behavior, exact revision, build configuration, tests and rollback. For hardware-specific problems include a redacted description of CPU topology, OS and driver versions.

Use the Windows checks for scheduling and recovery changes. Exercise both themes and both startup and teardown for UI changes. For native work record ownership, synchronization, lifetime, invalidation, fallbacks and output parity. Compare a direct serial control and report regressions. The [evidence guide](docs/MEASUREMENTS.md) describes the measurement protocol.

Keep research isolated from the retail installer. Do not include private server details, raw sessions, credentials, proprietary files, saves or compiled game plugins. Keep integrity and anti-cheat protections intact. Use authorized development environments only. Leave generated installers unchanged in feature pull requests unless preparing a release.

Submit only material you have permission to contribute under the project license. Preserve all third-party notices.
