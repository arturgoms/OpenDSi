<p align="center">
  <img src="docs/img/banner.svg" alt="OpenDSi. The open-source game loader made for the DSi. GBA and DS games from your SD card." width="100%">
</p>

<p align="center">
  <b><a href="https://github.com/arturgoms/OpenDSi/releases/latest/download/OpenDSi.zip">Download</a></b> ·
  <a href="https://horrorpills.github.io/OpenDSi/">Website</a> ·
  <a href="https://horrorpills.github.io/OpenDSi/install.html">Installation</a> ·
  <a href="https://horrorpills.github.io/OpenDSi/manual.html">Manual</a> ·
  <a href="COMPATIBILITY.md">Game list</a>
</p>

GBA and DS games from your SD card, in one program with its own GBA engine, DS loader and menu.

<p align="center">
  <img src="docs/img/ui_screens.png" alt="Home screen, game list, upload, settings" width="100%">
</p>

## Install

You need a Nintendo DSi with [Unlaunch](https://dsi.cfw.guide/) and an SD card. The DSi XL and the 3DS are not tested.
This is a beta: back up your saves.

1. Unpack [OpenDSi.zip](https://github.com/arturgoms/OpenDSi/releases/latest/download/OpenDSi.zip) to the top folder of the SD card.
2. Copy games to `/roms/gba` and `/roms/nds`, or add them later by Wi-Fi.
3. Hold **A + B** while you turn on the DSi, and select **OpenDSi**.

To leave a game, hold **L + R + START + SELECT**.

## What makes it different

- **GBA games run as DSi code.** OpenDSi translates the game to native DSi code while you play, and uses the full 133 MHz of the DSi.
- **All in one program.** The menu, the GBA engine and the DS loader are one file, smaller than 1 MB.
- **Based on research.** The translator uses methods from more than 20 years of research, for example [flags that stay in the CPU](https://doi.org/10.1109/tmc.2026.3718184) (Yen et al., 2026), [an interpreter and a translator as a team](https://doi.org/10.1145/3798246) (Xu and Kjolstad, 2026) and [a list of used code for the next start](https://doi.org/10.1109/cgo51591.2021.9370314) (Ottoni and Liu, 2021). [All papers and authors](docs/dev/ARCHITECTURE.md#research)
- **Loads faster than a cartridge.** DS games typically load about 2× faster from the SD card.
- **Your games by Wi-Fi.** Open Upload on the DSi to add, rename, delete and back up games and saves in your browser. The SD card stays in the console.
- **Nothing to patch.** OpenDSi has its own GBA BIOS functions and prepares DS games in memory. You need no BIOS file, and your game files do not change.

Written from public hardware documents, without code from other loaders or emulators.

More: [architecture](docs/dev/ARCHITECTURE.md) · [hardware facts](docs/dev/HARDWARE.md) · [user interface](docs/dev/UI.md) · [changes](CHANGELOG.md)

Found a problem? [Open an issue](https://github.com/HorrorPills/OpenDSi/issues/new/choose). Do not add game files.

## OpenUI fork updates

This fork checks GitHub releases in [arturgoms/OpenDSi](https://github.com/arturgoms/OpenDSi/releases) using its own RSA signing key.
Install the fork's current `OpenDSi.nds` once on the SD card, connect the DSi to Wi-Fi, and enable **Look for updates** in Settings.
A newer signed release appears as a download icon on the home screen. You can also select **Check for updates** in Settings to check immediately.

Fork releases use the upstream version followed by the revision in `src/common/openui_version.h` (for example, `0.5.8.1`).
For a new release, increment the revision and build the ROM. Package it using the matching full version, with the private key kept locally and ignored by Git:

```sh
KEY=secrets/openui-update.pem bash src/tools/package.sh 0.5.8.1
```

Publish `src/OpenDSi.nds`, `dist/OpenDSi.zip`, and the signed `dist/OpenDSi.upd` under a GitHub release tag matching the full version. Archive the two generated package files before packaging the next release.
Keep a private backup of the signing key so future releases can be verified by consoles already running the fork.

**Upstream PRs:** exclude the fork update-channel changes, including its public key, repository URL and version numbering, from pull requests to HorrorPills/OpenDSi.

## Build it yourself

You need the [Wonderful toolchain](https://wonderful.asie.pl/) with [BlocksDS](https://blocksds.skylyrac.net/).

```sh
source env.sh                      # paths of the toolchain
third_party/dswifi_ipv4/build.sh   # one time: the Wi-Fi library
cd src && make                     # makes OpenDSi.nds
```

## Credits and license

Hardware facts: [GBATEK](https://problemkaputt.de/gbatek.htm) by Martin Korth. The SD card, file system and Wi-Fi drivers come from
[BlocksDS](https://blocksds.skylyrac.net/). Native UI fonts are [Spleen](src/tools/ui_assets/Spleen-LICENSE.txt). The web upload interface uses [Nunito](src/tools/ui_assets/Nunito-OFL.txt).

Copyright (C) 2026 HorrorPills and the OpenDSi contributors. OpenDSi is free software under the
[GNU General Public License, version 3](LICENSE). There is no warranty. Parts from other projects keep their own licenses:
[THIRD_PARTY_LICENSES.txt](THIRD_PARTY_LICENSES.txt).

Nintendo DSi, Nintendo DS and Game Boy Advance are trademarks of Nintendo. OpenDSi is not connected with Nintendo.
