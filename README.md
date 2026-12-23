# ZX Recomp

ZX Recomp turns your own copy of a ZX Spectrum game into a native Windows or Linux game. The game's Z80 code is translated to
C and compiled on your PC: the game runs natively, not in an emulator.

No game is included. You need the game's tape (.tzx, .tap) or a snapshot of it (.z80, .sna, .szx). The launcher
recognises the known releases (the TOSEC dumps) and builds each game it finds in your games folder, in a few seconds.

## Features

- A full-screen launcher for a controller, the keyboard or the mouse: the games' screens, facts and videos (from a
  Batocera or RetroBat gamelist, if your games have one), each game's character walking along the bottom
- The real 48K's timing, the screen's memory contention included: the games run and slow down as on the original,
  and the border's colour changes show where the beam was (stripes and flashes)
- Colour clash fix: the sprites keep their own colours (in the games that have one)
- Painted backgrounds behind the play area in 39 games, in many a picture for each room, level or zone (in Elite a planet of its own for every system); in 26 games the scene lives: torches and candles, stars that twinkle and fall, dripping water, fireflies, birds, a lighthouse, the diver's bubbles. And music on a synth instead of the beeper (in the games that have them)
- The 128K's AY sound chip: IK+'s music and sounds, and the 128K music of Treasure Island Dizzy and Fantasy World Dizzy (the Music option: Beeper, Synth or AY)
- Stereo: the sounds from where they happen on the screen, on the beeper too (in 32 games), and the synth's voices and drums spread left and right (off at first)
- RetroArch slang shader presets (CRT, scanlines and more), through librashader
- Controllers through SDL 3, with rumble when you lose a life or take a blow (in 40 games); every game can be played from start to end with the controller only, with the Spectrum's keyboard on the screen where a game asks for a name
- Cheats from the emulators' trainers, and high scores kept from one session to the next (in 23 games)
- Save states: four slots for each game, from the game's menu (F8 save, F9 load), and the launcher continues from the last one saved

## Supported games

- Alien 8 (Ultimate Play the Game, 1985)
- Ant Attack (Quicksilva, 1983)
- Atic Atac (Ultimate Play the Game, 1983)
- Back to Skool (Microsphere, 1985)
- Bruce Lee (U.S. Gold, 1985)
- Chuckie Egg (A'n'F Software, 1983)
- Cookie (Ultimate Play the Game, 1983)
- Cyclone (Vortex Software, 1985)
- Daley Thompson's Decathlon, day 1 and day 2 (Ocean Software, 1984)
- Dizzy (Code Masters, 1987)
- Elite (Firebird, 1985)
- Fantasy World Dizzy (Code Masters, 1989)
- Firelord (Hewson Consultants, 1986)
- Frankie Goes to Hollywood (Ocean Software, 1985)
- Head over Heels (Ocean, 1987)
- Horace and the Spiders (Sinclair Research, 1983)
- Horace Goes Skiing (Melbourne House, 1982)
- Hungry Horace (Melbourne House, 1982)
- IK+ (System 3, 1987)
- Jet Set Willy (Software Projects, 1984)
- Jetpac (Ultimate Play the Game, 1983)
- Knight Lore (Ultimate Play the Game, 1984)
- Lunar Jetman (Ultimate Play the Game, 1983)
- Manic Miner (Bug-Byte Software, 1983)
- Mikie (Imagine Software, 1985)
- Monty on the Run (Gremlin Graphics, 1985)
- Pentagram (Ultimate Play the Game, 1986)
- Pssst (Ultimate Play the Game, 1983)
- Pyjamarama (Mikro-Gen, 1984)
- R-Type (Electric Dreams, 1988)
- Saboteur! (Durell Software, 1985)
- Saboteur II (Durell Software, 1987)
- Sabre Wulf (Ultimate Play the Game, 1984)
- Scuba Dive (Durell Software, 1983)
- Skool Daze (Microsphere, 1984)
- The Great Escape (Ocean Software, 1986)
- The Trap Door (Piranha, 1986)
- The Way of the Exploding Fist (Melbourne House, 1985)
- Tornado Low Level (Vortex Software, 1984)
- Trashman (New Generation Software, 1984)
- Travel with Trashman (New Generation Software, 1984)
- Treasure Island Dizzy (Code Masters, 1988)
- Underwurlde (Ultimate Play the Game, 1984)
- Zombie Zombie (Quicksilva, 1984)

The releases each game accepts, its keys and its controller buttons are in the release's README.txt.

## How to use

1. Download the release from the [Releases](https://github.com/NephilimDM/zxrecomp/releases) page.
   - Windows (10 or 11, 64-bit): unzip `ZXRecomp-<version>.zip` and run `ZX Recomp.exe`.
   - Linux (64-bit, X11 or Wayland desktop, glibc 2.35 or newer: Ubuntu 22.04, Debian 12, Fedora 36 or later):
     extract `ZXRecomp-<version>-linux.tar.gz` and run `ZX Recomp`.
2. In the menu choose your games folder: the launcher finds the supported games in it and builds them. Or choose
   your copy of one game at a time.
3. Play. The built games are in the Games folder next to the launcher and also run on their own.

ZX Recomp also works with [Recomp Launcher](https://recomplauncher.com): the release's `recomplauncher.json` (Windows and Linux) asks
for your games folder, builds the games found in it (`--prepare <folder>`, no window) and starts the
launcher, its settings, games and records kept in Recomp Launcher's data folder. It also lists the games, each a
game of its own in Recomp Launcher whose Play opens the launcher on that game (`--select <id>`), its options and
cheats there as always.

## How it works

ZX Recomp contains none of the games' bytes: everything comes from your copy. The launcher loads your tape as a
Spectrum would (SkoolKit), translates the code it finds there to C
(`recomp.py`), and compiles it with the bundled TinyCC together with the runtime (`spectrum.c`, `video.c`: the
window, sound and controllers through SDL 3, the picture through OpenGL and librashader) into one program.

From the source tree, `launcher.bat` runs the launcher (Python 3.12; PySide6, SkoolKit and Pillow from
`third_party/python`).

## Licence

ZX Recomp is free software under the GNU General Public License version 3 (`LICENSE`).

Included software: SkoolKit (GPL-3.0-or-later), TinyCC (LGPL-2.1), SDL 3 (zlib), librashader (MPL-2.0),
FFmpeg (LGPL-2.1-or-later, only what MP4 videos need), Qt and PySide6 (LGPL-3.0), Pillow (MIT-CMU), Python (PSF), and
shader presets from libretro/slang-shaders (licences in each file). The Linux release also includes the GNU C Library's
and the Linux kernel's headers and start files the games are built with (LGPL-2.1-or-later, GPL-2.0 with the Linux
syscall note). Several recipes use instruction addresses from
disassemblies made with SkoolKit by Richard Dymond, nzeemin and Rasmus M (Elite).

ZX Recomp is not affiliated with the games' publishers or rights holders; the games' names belong to their owners.
