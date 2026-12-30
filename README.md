[![Build](https://github.com/MIASock/bento64/actions/workflows/build.yml/badge.svg)](https://github.com/MIASock/bento64/actions/workflows/build.yml)
[![Release](https://img.shields.io/github/v/release/MIASock/bento64)](https://github.com/MIASock/bento64/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/MIASock/bento64/total)](https://github.com/MIASock/bento64/releases)

# Bento
A menu for the SummerCart64 that shows your games as a wall of box art instead of a list of files.

| | |
|---|---|
| ![Wall of box art with wide and tall covers](./docs/images/bento-wall.png) | ![Japanese games on their own tab in the sidebar](./docs/images/bento-sidebar.png) |
| ![Filter by region and version](./docs/images/bento-filter.png) | ![Details of a game](./docs/images/bento-details.png) |

## Features
* **All games at once:** finds the games in all folders of the SD card, up to 6,000 of them (2,000 without an Expansion Pak).
* **Mixed wall:** wide and tall covers fit together, so Japanese box art is shown as it is.
* **More than N64:** tabs for SNES, NES, Game Boy and Sega games, which run in emulators on the N64.
* **Versions told apart:** covers are labeled with region and version. Filters show one region, or only one version of each game.
* **Your own sidebar:** keep filters as tabs, and hide the systems you don't need.
* **Favorites and recent games** have their own tabs.

Bento is based on [N64FlashcartMenu](https://github.com/n64brew/N64FlashcartMenu) V0.4.0 and keeps its features, such as 64DD disks, ROM patches, cheats, Controller Pak backups and a music player. Its [user guide](./docs/00_index.md) describes them.

## Setup
1. Download `sc64menu.n64` from the [latest release](https://github.com/MIASock/bento64/releases/latest) and copy it to the root directory of your SD card. Keep that name.
2. Copy your games to any folder.
3. Add [box art for N64 games](./docs/19_gamepak_boxart.md) to `/menu/metadata`.
4. For the other systems, add the emulators and covers described below.

Bento is only tested on the SummerCart64.

### Emulators
Put them in `/menu/emulators` with exactly these names:

| Tab | Games | Emulator | File name | Saves |
|---|---|---|---|---|
| SNES | `.sfc` `.smc` | [sodium64](https://github.com/Hydr8gon/sodium64/releases) | `sodium64.z64` | Yes |
| NES | `.nes` | [Neon64](https://github.com/hcs64/neon64v2/releases) | `neon64bu.rom` | Yes |
| GB | `.gb` `.gbc` | [gb64](https://lambertjamesd.github.io/gb64/romwrapper/romwrapper.html) ("Download Emulator" button) | `gb.v64` and `gbc.v64`, the same file twice | Yes |
| SEGA | `.sms` `.gg` `.sg` | [smsPlus64](https://github.com/fhoedemakers/smsplus64/releases) | `smsPlus64.z64` | No |

How well a game runs depends on the emulator, and not every game does.

### Covers for the other systems
On Windows, [`get-covers.ps1`](./get-covers.ps1) downloads the covers for the games on your card from the [libretro thumbnails](https://github.com/libretro-thumbnails/libretro-thumbnails). Run it with the letter of your SD card, and again after you add games:
```
powershell -ExecutionPolicy Bypass -File get-covers.ps1 -Card G:
```
You can also add covers yourself, as `/menu/metadata/<system>/<name of the ROM file>.png`. The systems are `snes`, `nes`, `gb`, `gbc`, `sms`, `gg` and `sg`.

## Controls
| Button | What it does |
|---|---|
| A | Start the game |
| START | Details of the game, with cheats and options for N64 games |
| C-Up | Add to favorites or remove. In the sidebar, remove the tab of a filter |
| C-Down | Filter the games of a system |
| L / R | Previous / next tab |
| Left, at the edge of the wall | Go to the sidebar |

To hide a system, go to the settings at the end of the sidebar.

## Building
The [developer guide](./docs/99_developer_guide.md) explains how to set up the tools. `make all` then creates `output/sc64menu.n64`.

## Credits
Bento would not exist without N64FlashcartMenu by [Mateusz Faderewski / Polprzewodnikowy](https://github.com/Polprzewodnikowy), [Robin Jones / NetworkFusion](https://github.com/networkfusion) and all of its [contributors](https://github.com/n64brew/N64FlashcartMenu/graphs/contributors). You can support its development on [Ko-Fi](https://ko-fi.com/networkfusion).

## License
This project is released under the [GNU AFFERO GENERAL PUBLIC LICENSE](LICENSE.md) as compatible with all other dependent project licenses.  
Other compatible or commercial license options may be available upon request with permissions of the original `N64FlashcartMenu` project authors / maintainers.  
* [Mateusz Faderewski / Polprzewodnikowy](https://github.com/Polprzewodnikowy)
* [Robin Jones / NetworkFusion](https://github.com/networkfusion)

## Open source software and licenses used
### Libraries
* [Reality Development Kit](https://github.com/n64brew/realitydevkit/tree/main) - [UNLICENSE License](https://github.com/n64brew/realitydevkit/blob/main/LICENSE.md)
* [libspng](https://github.com/randy408/libspng) - [BSD 2-Clause License](https://github.com/randy408/libspng/blob/master/LICENSE)
* [TJpgDec](https://elm-chan.org/fsw/tjpgd/) - [ChaN permissive license](https://elm-chan.org/fsw/tjpgd/en/appnote.html)
* [minimp3](https://github.com/lieff/minimp3) - [CC0 1.0 Universal](https://github.com/lieff/minimp3/blob/master/LICENSE)
* [miniz](https://github.com/richgel999/miniz) - [MIT License](https://github.com/richgel999/miniz/blob/master/LICENSE)
* [dr_flac](https://github.com/mackron/dr_libs) - [MIT License](https://github.com/mackron/dr_libs/blob/master/LICENSE)

### Sounds
See [License](https://pixabay.com/en/service/license-summary/) for the following sounds:
* [Cursor sound](https://pixabay.com/en/sound-effects/click-buttons-ui-menu-sounds-effects-button-7-203601/) by Skyscraper_seven (Free to use)
* [Actions (Enter, Back) sound](https://pixabay.com/en/sound-effects/menu-button-user-interface-pack-190041/) by Liecio (Free to use)
* [Error sound](https://pixabay.com/en/sound-effects/error-call-to-attention-129258/) by Universfield (Free to use)

See [License](https://creativecommons.org/licenses/by/4.0/) for the following sounds:
* [Flying Dreams](https://www.playonloop.com/2017-music-loops/flying-dreams/) POL-flying-dreams-short
* [Warm Waves](https://www.playonloop.com/2011-music-loops/warm-waves/) POL-warm-waves-short
* [Blue Horizon](https://www.playonloop.com/2010-music-loops/blue-horizon/) by PlayOnLoop.com - POL-blue-horizon-short
* [White Stones](https://www.playonloop.com/2010-music-loops/white-stones/) by PlayOnLoop.com - POL-white-stones-short

### Emulators
* [neon64v2](https://github.com/hcs64/neon64v2) by *hcs64* - [ISC License](https://github.com/hcs64/neon64v2/blob/master/LICENSE.txt)
* [sodium64](https://github.com/Hydr8gon/sodium64) by *Hydr8gon* - [GPL-3.0 License](https://github.com/Hydr8gon/sodium64/blob/master/LICENSE)
* [gb64](https://github.com/lambertjamesd/gb64) by *lambertjamesd* - [MIT License](https://github.com/lambertjamesd/gb64/blob/master/LICENSE)
* [smsPlus64](https://github.com/fhoedemakers/smsplus64) by *fhoedmakers* - [GPL-3.0 License](https://github.com/fhoedemakers/smsplus64/blob/main/LICENSE)
* [Press-F-Ultra](https://github.com/celerizer/Press-F-Ultra) by *celerizer* - [MIT License](https://github.com/celerizer/Press-F-Ultra/blob/master/LICENSE)

### Fonts
* [Firple](https://github.com/negset/Firple) by *negset* - (SIL Open Font License 1.1)
