# PokeTV — BananaOS (RG DS Plus)

A Pokémon episode player for the Anbernic RG DS Plus running
BananaOS: full-screen video on the top display, catalog and
controls on the bottom. Lightweight, minimal, and focused on
performance and battery life, in line with the BananaOS
philosophy. No bezels, no IPTV, and no radio.

Full streaming catalog from
[Pokémon Project](https://pkproject.net): the Ash series
(25 seasons, 1,236 episodes) and the Liko / Horizons series
(3 seasons, 136 episodes). Titles in 8 languages, descriptions
in Latin American Spanish and English, per-language audio
depending on the source, Continue Watching, favorites, history,
shuffle, playback speed, and language settings. Fresh installs
default to English.

![Home](../../docs/screenshots/inicio.jpg)
![Season](../../docs/screenshots/temporada.jpg)
![Settings](../../docs/screenshots/configuracion.jpg)
![Player](../../docs/screenshots/reproductor.jpg)

## Installation

1. Download the release zip (`PokeTV-0.1.zip`).
2. Extract it and copy `PokeTV.sh`, the `PokeTV/` folder, and
   `media/` to `roms/ports` on the SD card (over SMB works).
3. Launch **PokeTV** from the Ports shelf with Wi-Fi on: it
   streams, episodes are not downloaded.

To update, copy the new version over the old one; your
settings, position, watched marks, favorites, and history are
kept.

## Controls

- **D-pad / analog stick**: navigate. **L/R**: row or page.
- **A**: open / play. **B**: back (on the home screen it asks
  for confirmation before closing). **X** on an episode:
  options (favorite, watched, go to its season).
- **Anbernic button**: settings (app, title, description, and
  audio languages, bottom-screen power-off, playback speed).
- During playback: **A** pauses, **L/R** seek −10/+10 s,
  **X/Y** play the next episode, **B** returns to the catalog,
  and there are touch buttons on the bottom screen (previous,
  speed, audio, favorite, exit). After 10 s without input, the
  bottom screen turns off to save battery; any button wakes it.
- In menus, the top screen shows a bar with Wi-Fi, clock, and
  battery, plus a short controls guide.

## Credits and licenses

A non-profit fan project. **Not affiliated with Nintendo,
Game Freak, The Pokémon Company, or Pokémon Project.** Pokémon,
names, posters, logo, and descriptions belong to their
respective owners and are shown credited, as fair use to
identify each series and season; full details are on the app's
Info screen. Episodes stream from Pokémon Project with polite,
non-massive requests and are not redistributed.

- Episodes and titles: [Pokémon Project](https://pkproject.net).
  Descriptions: pokemon.com, with attribution.
- Posters: The Poster Database, user luiszalazar93.
- Wallpaper Poké Ball: SoyGalem via the Noun Project, CC BY 3.0.
- Icons: Lucide (ISC, derived from Feather MIT) and Kenney
  Input Prompts (CC0 1.0).
- PokeTV's own code: **MIT** license (see `LICENSE`).
- Player: a minimal custom-built libmpv. mpv is built with
  `gpl=true`, so that binary is **GPLv2 or later**; the FFmpeg
  inside is LGPLv3. Source offer, exact versions, and how it
  was built: `docs/BUILD-LIBMPV.md` and, in the package,
  `PokeTV/licenses/SOURCE.txt`, with all third-party license
  texts in `PokeTV/licenses/`.

## Changelog

- **0.1** — First public release: full Ash and Liko catalog,
  titles in 8 languages, Latin American Spanish/English
  descriptions, per-language audio,
  Continue Watching/favorites/history/shuffle, playback speed,
  settings, notification bar, and controls guide. Earlier
  development was internal prototyping.
