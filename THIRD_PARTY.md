# Licensing and attribution

Original Hyperion source, documentation and project artwork in this release use GNU GPL version 3. See [LICENSE](LICENSE). Existing third-party copyright notices, exceptions and license terms remain in effect for their respective files.

| Material | Origin and terms |
| --- | --- |
| MTA streaming reference, original code in proposed changes and tests | [Multi Theft Auto source](https://github.com/multitheftauto/mtasa-blue), [GPLv3](integration/LICENSE). The 1.6 reference is [CClientStreamer.cpp](https://github.com/multitheftauto/mtasa-blue/blob/64cb8b3af1faccc33c470be024b9221f5ea2e5a5/Client/mods/deathmatch/logic/CClientStreamer.cpp). The other pin is [dbd06997](https://github.com/multitheftauto/mtasa-blue/commit/dbd06997a90738adfbfc035be1cc88a012e17fce). Hyperion's 14 December 2026 changes add experimental client-side controls, sorting, rendering and offline validation. |
| Native Core 0.8.5 experiments and provider diffs | Modified MTA source under [GPLv3](integration/LICENSE). The experimental 1.6 series uses [64cb8b3](https://github.com/multitheftauto/mtasa-blue/commit/64cb8b3af1faccc33c470be024b9221f5ea2e5a5). The [provider patch revisions](integration/native-core-0.8.5/option-a/revisions.json) identify the separate upstream bases. Hyperion modifications dated 15 December 2026. |
| MinHook | [Tsuda Kageyu and contributors](https://github.com/TsudaKageyu/minhook). Vendored standalone dependency with [license and disassembler notices](standalone/ParallelPlanes/minhook/LICENSE.txt) and [authors](standalone/ParallelPlanes/minhook/AUTHORS.txt). |
| Intel PresentMon 2.6.1 x64 | [Intel PresentMon](https://github.com/GameTechDev/PresentMon). Separate Intel-signed executable used to capture presentation events. [MIT license](packaging/PresentMon-LICENSE.txt). The build checks SHA-256 809C339627136CB618B1C702A330045614D90BED42A9A4C74F0D817D8142845A. |
| MTA development target dependencies | See the [notices](integration/notices) for GoogleTest, Crypto++, zlib, bcrypt and sparsehash. Development builds use a separately obtained upstream source checkout. |
| .NET, Visual Studio, Windows SDK, CMake and WiX | External runtime or build requirements. Their installers and tool caches are excluded. |

Game names and trademarks belong to their respective owners. The project license does not grant rights to GTA or proprietary MTA networking binaries.
