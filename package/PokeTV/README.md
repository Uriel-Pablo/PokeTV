# PokeTV — BananaOS (RG DS Plus)

A Pokémon episode player for the Anbernic RG DS Plus running BananaOS: full-screen video on the top display, catalog and controls on the bottom. Lightweight, minimal, and focused on performance and battery life, in line with the BananaOS philosophy. No bezels, no IPTV, and no radio.

Full streaming catalog from [Pokémon Project](https://pkproject.net): the Ash series (25 seasons, 1,236 episodes) and the Liko / Horizons series (3 seasons, 136 episodes). Titles in 8 languages, descriptions in Latin American Spanish and English, per-language audio depending on the source, Continue Watching, favorites, history, shuffle, playback speed, and language settings. Fresh installs default to English.

![Home](../../docs/screenshots/inicio.jpg)
![Season](../../docs/screenshots/temporada.jpg)
![Settings](../../docs/screenshots/configuracion.jpg)
![Player](../../docs/screenshots/reproductor.jpg)

## Installation

1. Download `PokeTV-0.1-completo.zip` from the [v0.1 release](https://github.com/Uriel-Pablo/PokeTV/releases/tag/v0.1).
2. Extract the ZIP onto the BananaOS SD card, preserving the folder structure (`PokeTV/` inside `Apps/` on the first partition, and `media/` at the root of the first partition).
3. Restart the console or refresh the app list. PokeTV will appear with its icon and box art.

An internet connection is required for the catalog and streaming.

## Features

- Dual-screen layout: video on top (640×480), catalog/controls below (640×480), with touch support.
- Series, season, and episode browsing with artwork, title, description, and date.
- Continue Watching with the exact position, history, favorites, shuffle (R1), and search by number (R2).
- Skip intro/outro: L1/L2 −10 s, R2 +30 s, and L2+R2 to skip 90 s.
- Playback speed from 0.5× to 2×, a screen-off mode (X) to save battery, and a settings menu (Y).
- Titles in 8 languages (es, en, ja, fr, it, de, pt, ko) and descriptions in Latin American Spanish/English. The interface supports es/en/ja/fr/it/de.
- C11 + SDL2 + libmpv (hardware decoding). Approximately 2.2 MB.

## Controls

| Button | Catalog | Player |
| --- | --- | --- |
| D-pad / left stick | Navigate | D-pad: seek/skip intro-outro · stick: episode/volume |
| A | Open / play | Pause |
| B | Back | Back to catalog |
| X | Favorite | Screen off |
| Y | Settings | Speed |
| L1 / R1 | Previous / next season | −10 s / shuffle |
| L2 / R2 | Jump to a season / search by number | −90 s / +30 s (L2+R2: +90 s) |
| Start | Continue Watching | Continue Watching |
| Select | Favorites | Favorites |
| Touch | Tap items and buttons | Buttons and seek bar |

## Package structure

```
package/
  PokeTV/            -> Apps/PokeTV/ on the SD card (first partition)
    PokeTV           binary (aarch64)
    launch.sh        launcher
    icon.png         icon (192×192)
    logo.png         logo
    caratulas.jpg    artwork sheet (6×6)
    config.json      default settings
    LICENSE          MIT
  media/box/
    PokeTV.png       box art -> media/box/ on the SD card
```

## Building

Requires the BananaOS toolchain (aarch64, SDL2, libmpv):

```sh
make
```

## Credits and license

- Episode catalog and streams: [Pokémon Project](https://pkproject.net).
- Artwork: The Pokémon Company / Nintendo (fan project, not affiliated).
- Code: MIT (see `LICENSE`).
