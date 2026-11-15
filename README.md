# Zelda3-3dsport

A port of *The Legend of Zelda: A Link to the Past* to the Nintendo 3DS. It's built on top of
[snesrev/zelda3](https://github.com/snesrev/zelda3), the C reimplementation of the game, and it
runs as a .3dsx homebrew on an Old 3DS (that's the console I develop and test on).

Spanish version: [README.es.md](README.es.md)

**This repo has no ROM, no data taken from a ROM and no translation patches, and it won't.**
You need your own US ROM.

## What it does so far

- Runs on an Old 3DS with the game logic at 60 per second. The picture reaches about 59 in normal view;
  in wide view it's 29 to 59 depending on the area (still being optimized).
- Three view modes: normal (256 px), wide (400 px) and stretched.
- The bottom screen shows the map, hearts, items and a few buttons.
- A "QoL" mode with some quality of life changes, plus a few mechanics from the GBA version
  and from Redux (still being worked on).
- Language menu at startup (English, plus any language you build from your own translated ROM).

## The asset builder

The game needs a `zelda3_assets.dat` file. Instead of shipping one, there's a second app,
`zelda3_builder.3dsx`, that makes it on the console from your own ROM. Copy your US ROM (and
optionally a translated ROM or patch) to `sdmc:/3ds/zelda3/`, open the builder from the
Homebrew Launcher, press A, and when it finishes open the game. It also writes a log to
`sdmc:/3ds/zelda3/saves/builder.log` if something goes wrong.

## Building

You need devkitPro with the 3DS libraries (libctru).

```
make                      # the game
make -f Makefile.builder  # the asset builder
```

Copy both .3dsx files to `sdmc:/3ds/`.

## Not done yet

- A data layer based on Redux/GBA (graphics, texts, music)
- MSU-1 music
- Drawing on the GPU, and maybe stereoscopic 3D
- A CIA launcher

## Credits and links

This repo doesn't include or distribute any ROM, patch or game data. Everything below is linked to the
authors' own pages:

- [snesrev/zelda3](https://github.com/snesrev/zelda3): the C reimplementation this port is built on (MIT).
- [Spanish translation by D_Skywalk](https://david.dantoine.org/proyecto/25/): the translated ROM or patch
  you can use with the builder. Get it from the author and follow their instructions.
- [A Link to the Past Redux by ShadowOne333](https://github.com/ShadowOne333/A-Link-to-the-Past-Redux)
  (GPLv3): optional, only for the Redux mechanics and data I'm working on. Nothing from it is in this repo.
- [camthesaxman/zeldaalttp](https://github.com/camthesaxman/zeldaalttp): disassembly of the GBA version.
  I only read it to understand how the original behaves. No code or data was copied from it.

## License

MIT, same as zelda3. See [LICENSE](LICENSE) and [NOTICE.md](NOTICE.md).
This is a fan project and has nothing to do with Nintendo.

## License

MIT, same as zelda3. See [LICENSE](LICENSE) and [NOTICE.md](NOTICE.md).
This is a fan project and has nothing to do with Nintendo.
