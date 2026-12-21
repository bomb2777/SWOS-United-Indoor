<p align="center"><img src="docs/images/swosunited-logo.png" alt="SWOS United" width="420"></p>

# SWOS United Indoor

> **A fork of [SWOS United](https://github.com/SWOS-United/SWOS-United)** -- *Sensible World of
> Soccer*, rebuilt in C, with online play. This fork adds **INDOOR**: six-a-side football in a
> hall with glass walls, offline, online and ranked. Everything else is SWOS United 1.0.

These are **test builds**: INDOOR is meant to become part of SWOS United itself. They install
beside SWOS United, keep their own settings and saves, and use their own server, so nothing you do
here touches your SWOS United.

<p align="center"><b><a href="https://github.com/bomb2777/SWOS-United-Indoor/releases">Download from the releases page</a></b></p>

<p align="center"><img src="docs/images/screenshots/indoor/linoleum.png" alt="An indoor match on linoleum" width="640"></p>

## What INDOOR is

- **Six a side in a hall.** The ball never goes out: it comes off the glass. Goals, fouls, the
  keeper's throw over the halfway line and half time are the only stoppages. 2 x 20 minutes.
- **Three floors**, each playing like a SWOS pitch type:
  - **LINOLEUM** -- fast and bouncy (hard)
  - **ASPHALT** -- fast and slippery (frozen)
  - **ARTIFICIAL GRASS** -- like a normal pitch
- **HALFWAY LINE RULE** on or off: with it on, a keeper's throw over the halfway line is a free
  kick to the other side.
- **The hall's rules:** a red card is a 5-minute time penalty, after which the player comes back;
  substitutions while the keeper holds the ball, as many as you like; a two-man wall at free kicks
  near goal.
- **Six indoor tactics** (2-2-1, 2-1-2, 1-2-2, 3-1-1, 1-3-1, 1-1-3) and **six of your own** in the
  tactic editor.
- **Online and ranked:** ranked matches in the hall count in the **SWOS Indoor** ranking on
  [swos.swosunited.com](https://swos.swosunited.com).
- All of SWOS United's play styles, widescreen, replays, and the Amiga 1200 version.

## Screenshots

| | |
|---|---|
| ![FRIENDLY](docs/images/screenshots/indoor/friendly.png) | ![The lobby](docs/images/screenshots/indoor/lobby.png) |
| FRIENDLY: the floor and the halfway line rule | The online lobby: the host picks the floor |
| ![Asphalt](docs/images/screenshots/indoor/asphalt.png) | ![Artificial grass](docs/images/screenshots/indoor/artificial_grass.png) |
| ASPHALT | ARTIFICIAL GRASS |
| ![Linoleum](docs/images/screenshots/indoor/linoleum.png) | ![The stands](docs/images/screenshots/indoor/stands.png) |
| LINOLEUM: players behind the front glass | The stands behind the glass |

## Install (Windows 10 or later)

1. **Download** the Windows package from the [releases page](https://github.com/bomb2777/SWOS-United-Indoor/releases) (under *Assets*) and
   unpack it into a folder of its own.
2. You need **your own copy of *Sensible World of Soccer 96/97***: the PC version from
   [GOG](https://www.gog.com/en/game/sensible_world_of_soccer_9697) is the easiest. The game's
   graphics, music and teams are not included.
3. Run **`swosunited-setup.exe`** once: it makes the game data from your copy.
4. Start **`SWOS.exe`**. If Windows warns about an unknown publisher, click **More info**, then
   **Run anyway**: the builds are not signed.

Settings, saves and game data are in `Documents\SWOSU-Indoor`.

The first start puts a **SWOS-United-Indoor** shortcut on your desktop. From then on the game
**updates itself**: when a new version is out, the main menu offers it (UPDATE NOW / LATER), and
only the files that changed are downloaded. (Copies from before v1.0-indoor.2 cannot do this yet:
download that version once.)

## Play

- **Offline:** PRACTICE -> FRIENDLY MATCH. INDOOR is already on LINOLEUM; click it for another
  floor, or OFF for an outdoor friendly.
- **Online:** [register](https://swos.swosunited.com/register) an account, then MULTIPLAYER and
  log in. The lobby starts in the hall; the host picks the floor under PITCH TYPE.
- **Ranked** is played in the hall only. A match appears in the ranking about five minutes after
  a player has left the lobby.

Both players need the **same version**, and you only meet players of these test builds, not
SWOS United's.

## Found a bug?

INDOOR's bugs: [this fork's issues](https://github.com/bomb2777/SWOS-United-Indoor/issues). Please attach `SWOS.log` from
`Documents\SWOSU-Indoor` and say when it happened. Anything that also happens in SWOS United
belongs [there](https://github.com/SWOS-United/SWOS-United/issues).

## For developers

- Branch `indoor`, on top of SWOS United's `main`. How INDOOR works: [docs/INDOOR.md](docs/INDOOR.md).
  Building: [docs/BUILDING.md](docs/BUILDING.md).
- The commits called **TEST BUILDS** (name, server, player folder, this README) are this fork's alone
  and not meant for SWOS United.

## License

Copyright (C) 2025-2026 Ben Baker and the OpenSWOS contributors, and the SWOS United
contributors.

SWOS United's own source code is free software: you can redistribute it and/or modify it
under the terms of the **GNU General Public License, version 3 or (at your option) any
later version** (GPL-3.0-or-later). See [LICENSE](LICENSE). In short: anyone who
distributes a build of SWOS United, changed or not, must make its complete source code
available under the same license.

It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without
even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

The license does **not** cover:

- ***Sensible World of Soccer* itself.** The game and its graphics, sound, music, data
  files and code are © Sensible Software and their current rights holders, and nothing
  here grants any right to them. SWOS United is a fan project and is not affiliated with
  Sensible Software or its current rights holders.
- **Third-party code in `third_party/`**, which keeps its own license (see each folder):
  GGPO-X, ENet, miniz, SimpleMatchmaker, opl_models, qrcodegen, pl_mpeg and C4ppy77's pitch-weather (MIT),
  mbedTLS (Apache-2.0 or GPL-2.0-or-later), Opal (public domain), dr_mp3 (public domain or
  MIT-0), and Tile Map Editor's runtime.
- **GeoLite2.** The matchmaking server can tell the players which country each of them
  connects from (`third_party/matchmaker/OPENSWOS.md`, "Countries"). This product includes
  GeoLite2 Data created by MaxMind, available from [https://www.maxmind.com](https://www.maxmind.com).
  The data file is the server operator's and is not part of this repository.
- **The season engine's rules in `src/rules/`**, which came under the MIT license
  (Copyright Davide Lorigliola, [src/rules/LICENSE-MIT](src/rules/LICENSE-MIT)).

## Support development

If you enjoy SWOS United and want to support its development:

- PayPal: <https://paypal.me/playaveli>

## Credits

**INDOOR** -- bomb2777, with testing and feedback from Pelorojo and ElMichaJ. Inspired by the indoor
mode of *FIFA: Road to World Cup 98*.

**SWOS United**, **OpenSWOS** and the original game -- everything this fork stands on:

```
Sensible World of Soccer

Developer                      Sensible Software
Publisher                      Renegade
Producer                       Graeme Boxall
Programmer / Coder             Chris Chapman
Graphics                       Jon Hare, Stoo Cambridge
Music & Sound                  Alex Joseph, Graham King, Jason Page,
                               Jon Hare, Richard Joseph

OpenSWOS

Project Manager                benbaker76
Port to C                      benbaker76
Reverse Engineering            benbaker76 (Amiga) / zkz (DOS)
AGA                            benbaker76
SWOS 2026-27 Mod               Aminta
Multiplayer (GGPO-X)           thd79
Server Help                    Redhair
Test Lead                      Playaveli
Beta Testers                   Brummie, crom1, ElMichaJ, Elsheimy, EMPI,
                               gatifun, Mladen, Mózg, petarku, Predicador,
                               Rebel, Redhair, starwindz, thd79, umtytm,
                               Yashalkok
Donators                       benbaker76, Playaveli, starwindz, Petarku,
                               gatifun, burellapaolo, az0man0,
                               Cartoplotus68, JoSon, aliko

SWOS United

Project Manager                Playaveli
Engineering Lead               benbaker76
SWOS 2020 Lead Developer       starwindz
Multiplayer (GGPO-X)           thd79
Webmaster                      ElMichaJ
XBLA Game Style                Redhair
Additional Programming         Redhair
Graphics                       Redhair
```

- **Ben Baker** ([github.com/benbaker76](https://github.com/benbaker76)) —
  reverse-engineered the SWOS Amiga 68k assembly in
  **[SWOS-RE](https://github.com/benbaker76/SWOS-RE)**, which this C port grew
  out of, and author of the port (originally two trees, `SWOS_C` for Amiga and
  `SWOS_C_SDL` for SDL, merged here into one).
- **Zlatko Karakaš** ([github.com/zlatkok](https://github.com/zlatkok/)) —
  reverse-engineered the original DOS version.
- **Richard Joseph** — RJP1 audio engine.
- **gabomdq** & contributors — SDL_GameControllerDB.
