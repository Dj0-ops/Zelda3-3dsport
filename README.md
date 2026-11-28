# Zelda3-3dsport

A port of *The Legend of Zelda: A Link to the Past* to the Nintendo 3DS, built on top of
[snesrev/zelda3](https://github.com/snesrev/zelda3), the C reimplementation of the game. It runs as a
`.3dsx` homebrew app and is developed and tested on an Old 3DS.

Spanish version: [README.es.md](README.es.md)

**This repository contains no ROM, no data extracted from a ROM and no translation patches, and it never will.**
You need your own US ROM.

💬 **Community:** [join the Discord](https://discord.gg/M9WFHrMzYX) for questions, bug reports and suggestions.

## Features (v0.1)

- Game logic at a steady 60 ticks per second on an Old 3DS. The picture runs at about 59 images per second in
  normal view and between 30 and 59 in wide view depending on the area (still being optimized).
- Three views: normal (256 px), wide (400 px) and stretched.
- The bottom screen shows the map, hearts, items and a few touch buttons.
- **Deluxe mode**: quality-of-life changes plus a few mechanics from the GBA version and from Redux, with
  per-save options (still a work in progress).
- Language menu at startup: English, plus every language you build from your own translated ROM or patch.

## Requirements

- A Nintendo 3DS / 2DS with homebrew access (Homebrew Launcher). Tested on an Old 3DS.
- Your own **US ROM** of *A Link to the Past* (`.sfc` / `.smc`).
- Optional: a translated ROM or its patch (`.ips`, `.ups`, `.bps`) for extra languages, for example
  [D_Skywalk's Spanish translation](https://david.dantoine.org/proyecto/25/). Get it from its author.
- Optional, for sound: `sdmc:/3ds/dspfirm.cdc`, dumped from your own console.

## Installation

1. Download the ZIP from the **Releases** section and extract it to the **root of your SD card**
   (it merges with your existing `3ds` folder). You should end up with:

   ```
   SD:/
   └── 3ds/
       ├── zelda3.3dsx              <- the game
       └── zelda3/                  <- game data (the name must be exactly "zelda3")
           ├── zelda3_builder.3dsx  <- the asset builder
           └── LEEME.txt
   ```

2. Copy your US ROM into `sdmc:/3ds/zelda3/`. Put any translated ROM or patch in the same folder.
3. Open **zelda3** from the Homebrew Launcher. Because `zelda3_assets.dat` does not exist yet, the game offers to
   open the builder: press **A**. It recognizes your ROM and patches and creates `zelda3_assets.dat` (plus one
   `zelda3_assets_<language>.dat` per extra language) in a few seconds per file. If something fails, check
   `sdmc:/3ds/zelda3/saves/builder.log`.
4. When it finishes, press **A** to return to the Home menu and open **zelda3** again. That's it.

Notes:

- After the first run the ROM and patches are no longer needed on the SD card, but **keep them** (and back up your
  saves) before every update: a future version may ask you to rebuild the `.dat`. To rebuild it manually, hold **X**
  while the game starts.
- If you have a save from an emulator (`.sav` / `.srm`), put it in `sdmc:/3ds/zelda3/saves/`.

## At startup

- **Save file**: if there are importable saves, the game lets you pick one (↑/↓, **A** to choose, **B** to skip).
  Hold **R** at startup to see the list again.
- **Language**: with more than one language, a menu appears. Your choice is remembered. Hold **L** at startup to
  choose again.

## Controls

| 3DS | Game |
|---|---|
| D-Pad | Move Link / menus |
| A, B, X, Y | Same as the SNES pad |
| L / R | Switch item (Deluxe mode); hold to open the quick bar |
| START | Pause / item menu |
| SELECT | Save menu (Deluxe mode: Continue / Save / Save and quit) |
| START + SELECT + L + R | Quit the game |

### Bottom screen (touch)

- **View** (left button): normal / wide / stretched. It is remembered.
- **Bar** (middle button): hearts and rupees on the top screen, the bottom screen, or both.
- **Mode** (button on the right edge): a tap switches between Original and Deluxe; holding it for about a second
  opens that save's options.
- In dungeons, the map has buttons to change floor.

## Original and Deluxe modes

- **Original**: the game as it is.
- **Deluxe**: fixes and conveniences, configurable per save (stored in `saves/qol_slotN.ini`): the sword collects
  items and breaks pots, more active bombs, bug fixes, L/R item switching, full hearts on load, the fairy heals
  8 hearts, a 24-slot inventory (shovel and flute split, one slot per bottle), a boss health bar, a dungeon
  banner, a GBA-style save menu, and saving inside a dungeon resumes at its entrance.
- **GBA / Redux-inspired mechanics** (each can be turned off): damaging lamp, silver arrows that break pots,
  a boomerang that cuts grass, Hurricane Spin, a sword that cuts signs, double damage to Link and +50% boss health.
- **Quick bar**: hold L or R for about half a second, move with ←/→ and press **A** to equip. The game pauses
  meanwhile.

## Configuration

The first run creates `sdmc:/3ds/zelda3/zelda3_3ds.ini` with commented examples. Lines look like `Key = value`:

| Key | What it does |
|---|---|
| `Language` | Text language (its `.dat` must exist) |
| `Display` | `normal`, `wide` or `stretch` |
| `Mode` | `original` or `deluxe` |
| `Hud` | `top`, `bottom` or `both` |
| `WideMax`, `WideCheck`, `WideFill`, `WideEdge` | Wide view tweaks |
| `QuickBarMs` | Milliseconds to open the quick bar (0 disables it) |
| `DamageMul` | Damage taken by Link in % (100 normal, 200 double) |
| `BossBar`, `BossTough` | Boss health bar / tougher bosses |
| `SaveQuitExit`, `ResumeDungeon`, `FullHeartsOnLoad` | Deluxe save and load behavior |

Each Deluxe option can also be set to `0` or `1` by name (`LampDamage = 0`, `HurricaneSpin = 1`, ...).

Everything is stored in `sdmc:/3ds/zelda3/`: `saves/sram.dat` (your save; a backup `sram.prevN` is made before it
is replaced), `saves/qol_slotN.ini`, `saves/lang.txt`, `zelda3_3ds_state.ini` and the logs.

## Troubleshooting

- "Folder does not exist": the folder must be named exactly `sdmc:/3ds/zelda3/`.
- "Could not read zelda3_assets.dat": hold **X** at startup to open the builder
  (`zelda3_builder.3dsx` must be in `sdmc:/3ds/zelda3/`).
- No sound: `sdmc:/3ds/dspfirm.cdc` is missing.
- Garbage at the edges of wide view: lower `WideMax` to 72 or set `WideEdge = black`.
- Slow in wide view: use normal view. Areas with lots of transparency (rain, Death Mountain) are the slowest.

## Building from source

You need [devkitPro](https://devkitpro.org/) with the 3DS libraries: libctru, citro3d and citro2d.

```
make                      # the game
make -f Makefile.builder  # the asset builder
```

Copy the game to `sdmc:/3ds/zelda3.3dsx` and the builder to `sdmc:/3ds/zelda3/zelda3_builder.3dsx`.

## Roadmap

- A data layer based on Redux/GBA (graphics, texts, music)
- MSU-1 music
- Rendering the backgrounds on the GPU, and maybe stereoscopic 3D
- A CIA installer

## Community

For questions, bug reports and suggestions, join the [Discord](https://discord.gg/M9WFHrMzYX) or open an issue here on GitHub. ROMs,
patches and links to get them are not allowed on the Discord.

## Credits

This repository does not include or distribute any ROM, patch or game data. Everything below links to the
authors' own pages:

- [snesrev/zelda3](https://github.com/snesrev/zelda3): the C reimplementation this port is built on (MIT).
- [D_Skywalk's Spanish translation](https://david.dantoine.org/proyecto/25/): the translated ROM or patch you can
  use with the builder. Get it from the author and follow their instructions.
- [A Link to the Past Redux by ShadowOne333](https://github.com/ShadowOne333/A-Link-to-the-Past-Redux) (GPLv3):
  optional, only for the Redux mechanics and data being worked on. Nothing from it is in this repository.
- [camthesaxman/zeldaalttp](https://github.com/camthesaxman/zeldaalttp): disassembly of the GBA version. It was
  only read to understand how the original behaves; no code or data was copied.
- Icon artwork by [Orion.insane](https://www.instagram.com/orion.insane).

## License

MIT, same as zelda3. See [LICENSE](LICENSE) and [NOTICE.md](NOTICE.md).
This is a fan project and is not affiliated with Nintendo.
