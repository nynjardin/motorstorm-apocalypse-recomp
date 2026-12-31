<p align="center">
  <img src="assets/logo.png" alt="MotorStorm: Apocalypse" width="512">
</p>

# MotorStorm: Apocalypse on PC, by static recompilation

A native Windows port of **MotorStorm: Apocalypse** (PS3, BCES00484, with its 1.06 update). The
game's PowerPC and SPU code is translated to C++ with [ps3recomp](https://github.com/sp00nznet/ps3recomp),
then compiled with a runtime that stands in for the console (Direct3D 12, sound, controller, local
network).

**This repository contains neither the game nor the firmware.** It only holds our own work: the
port's sources, the launcher, the scripts and our changes to ps3recomp. You need your own disc of
the game and the firmware of your own console to use it.

## What's new (December 2026)

- **The launcher installs the game** (0.8.0 and later): choose your PS3 firmware, press **Install**,
  and it builds the game from your own disc. Use
  [the latest release](https://github.com/nynjardin/motorstorm-apocalypse-recomp/releases/latest):
  0.8.0 to 0.8.2 stopped on a download error, fixed in 0.8.3. From 0.8.4 it warns you when the work
  folder holds the game: that one must not be deleted afterwards.
- **Steering wheels with force feedback**, whatever the brand: in testing, see below.
- **Split screen**: the second player can join, and the views use the whole width of a wide screen.
- **PlayStation, Switch and DirectInput controllers**, without DS4Windows or Steam Input.
- **Picture**: AMD FSR 3.1 temporal anti-aliasing, SMAA, the game's own motion blur, sharp grass and
  distant ground, cleaner vehicles with frame generation.
- **Intel XeSS frame generation** (0.8.6), the recommended choice beside AMD's: the vehicles stay cleaner, above all during boost.
  It works on most graphics cards, not only Intel's.
- **A copy of the disc without `PS3_GAME\INSDIR`** can be installed (0.8.6): the launcher takes the game's official update packages from a
  folder, whatever their names, or downloads them from PlayStation's update server.
- **Frame rate**: 30, 60, 144 or unlimited.
- **The Alt key** no longer freezes the picture when the game runs in a window.
- **Plugging in or removing a device** can no longer freeze the game while Windows is slow to read the controller (0.8.5).

## In testing

These are in the current sources, but not proven yet. If you try one, please say how it went in an
[issue](https://github.com/nynjardin/motorstorm-apocalypse-recomp/issues), even when it works.

| Feature | Tried so far | Not tried yet |
|---|---|---|
| Steering wheels, force feedback | a simulated wheel and simulated motors | any real wheel, separate pedals, split screen with a wheel |
| Installation by the launcher | this PC, and two players' PCs | installing Microsoft's build tools on a PC that has none |
| Installing a disc copy without `INSDIR` | the packages found in a folder or downloaded, checked, installed by RPCS3 | on another PC |
| HDR (off by default) | the HDR10 output runs without errors | its picture has not been judged on an HDR screen |
| PlayStation, Switch and DirectInput controllers | the Xbox controller only | a real controller of these types |
| Split screen | two players, one of them a scripted controller | a real second controller, three and four players |

**Trying a steering wheel:** it is off until you choose your wheel in the launcher, "Steering wheel" page.
The game then sees a Logitech G27, and your wheel's axes and buttons are passed to it.

1. Check the steering, the pedals and the buttons on that page.
2. Set the force feedback to 10 % (the default is 30 %), above all on a direct drive wheel.
3. Keep your hands clear of the spokes and press the test button: the wheel should pull gently to the
   **left**. If it goes right, tick "Inverted".
4. Raise the force little by little.

Reports go to [issue 3](https://github.com/nynjardin/motorstorm-apocalypse-recomp/issues/3): the
wheel's model, what was wrong, and the `[wheel]` lines of `Save\run.log`.

## Status (31 December 2026)

The game is playable from start to finish: menus, every race of the 1.06 update, photo mode,
multiplayer on a local network.

- **The 1.06 update is the version the port runs** (the game's last version: 35 circuits in Quick
  Race, "Alcatraz", the special events). Its executable is a different build from the disc's, so it
  is translated on its own; the build, the run scripts and the launcher use it by default. The
  disc's v02.00 build stays in the tree for comparisons only (`PORT_DISC=1`).
- **Speed** (i7-10700F, RTX 4070 SUPER): every one of the 35 circuits holds the game's 30 frames per
  second at 1920x1080 and at 5120x1440 with every setting at maximum (averages 29.5 to 30). What is
  left below: a few seconds of the two Vertigo circuits at 5120x1440, down to 25-27.
- **Above 30 FPS**: a frame-rate setting 30 / 60 / 144 / unlimited. Above 60 it applies to the race
  only (menus held at 60, movies at their own speed). On this PC the race is bounded by the
  processor, not the graphics card (the game's SPU work runs on the PC's cores): about 55 FPS at 720p.
- **Wide screens**: the game takes the resolution of the screen, 16:9, 21:9 or 32:9. On a wide
  screen the race is widened to the whole screen, while the menus, the interface (HUD) and the movies
  stay in 16:9, centred, as the game drew them.
- **Controllers**: Xbox-type controllers through XInput, and the others (PlayStation DualShock 4 and
  DualSense, Switch Pro Controller, DirectInput pads whose layout SDL knows) through
  [SDL 2](https://github.com/libsdl-org/SDL), built into the exe, with rumble; no DS4Windows or
  Steam Input needed. The launcher lists the controllers plugged in by name, to pick the one the game
  reads. Tried with an Xbox controller; a PlayStation or Switch controller has not been tried yet.
- **Split screen** (up to four players on one PC, Wreckreation > Quick Race): the second player
  joins with START on their controller. With two players each view is widened on a wide screen like the
  single-player race; the motion blur, frame generation and temporal anti-aliasing turn themselves
  off while several views are drawn. With "Everything at maximum" the split screen keeps the
  single-player detail (the console lowered shadows and detail with two to four players). Tried with
  two players at 5120x1440 (one of them a scripted controller): 27-30 FPS at maximum, 24 at the
  start; three and four players have not been tried.
- **Picture**: any render resolution (`PORT_RES`), textures with their mipmaps, sharper sun shadows
  drawn farther, grass, smoke and dust at full resolution, the game's own motion blur, and an
  "Everything at maximum" distance profile that draws much farther than the console.
- **Anti-aliasing and AMD FidelityFX**: FXAA, SMAA 1x, AMD FSR 3.1 temporal anti-aliasing,
  supersampling, AMD FSR 1.0 render scale with sharpening.
- **Frame generation**: Intel XeSS (recommended) or AMD FSR (one frame made between two of the game's; vehicles take their motion from the
  game's own velocity buffer). Intel's works on other makers' cards too: GeForce GTX 10 series, Radeon RX 5000 series and later.
- **A PC GRAPHICS screen in the game's own Options menu** (resolution, display, anti-aliasing,
  filtering, distance quality, motion blur, frame generation, FPS counter, button pictograms
  AUTO / PlayStation / Xbox), most settings applied at once; a QUIT entry in the main menu. The same
  settings are in the launcher.
- **Sound, music and movies** (the movies need FFmpeg's DLLs, see "Movies, and a smaller copy of the
  game").
- **Multiplayer on a local network with no server**, using the LAN mode the game already contains:
  played between two PCs, tried with up to four instances on one machine.
- **Photo mode** writes real JPEGs to `Save\Photos`; everything that belongs to the player (settings,
  saves, logs, photos) is in `Save\`, beside the exe.
- **Shaders**: all of the game's shaders are compiled at the first launch, behind the start picture
  (the first launch takes about a minute; later launches a few seconds).

### What is still missing

- Controllers: the keyboard is only a fallback when no controller is plugged in
  (arrows, Z / X / A / S, Enter = START; no key mapping, no mouse).
- Online play: the PSN libraries answer "offline". Playing over the Internet works only through a
  VPN that puts the PCs on one network; a replacement for the PSN services is a long-term goal.
- Small picture defects: lasers thinner than on the PS3, an intermittent white spotlight, some
  reflections and water.
- A pipeline compiled the first time it is met still costs a short hitch for a new player.

## What is in the repository

| Folder | Contents |
|---|---|
| [port/](port/) | the port's CMake project: `main.cpp`, answers to the console's libraries (`hle_overrides.cpp`), network (`net_hooks.cpp`), menu changes, build and run scripts |
| [launcher/](launcher/) | `Launcher.exe` (Tauri 2): settings, LAN games, starting the game from its own folder |
| [scripts/](scripts/) | translating the game (`lift_title.py`), SPU job modules, measurements, captures, debugging tools; each script says what it does in its header |
| [toolkit/](toolkit/) | our changes to ps3recomp (more than 150 patches): a diff to apply on the commit named in `BASE.txt`, plus the files we added |

What is not here, and never will be: the decrypted `EBOOT`, the translated code (`work/`), the
SPU images, extracted or modified game files, firmware files, the compiled exe.

## Releases

The [releases](https://github.com/nynjardin/motorstorm-apocalypse-recomp/releases) hold a zip with two files:
`Launcher.exe` (built with `launcher\build_public.bat`: our own icon, nothing of the game in it) and
`install_game.ps1`, the readable script its **Install** button runs. **The game's exe is not published and will not be**:
it is the game's own code, translated, and it belongs to its owners. The launcher
builds it on your PC, from your own disc and PS3 firmware: see the first part of [BUILDING.md](BUILDING.md).

## What you need to rebuild it by hand

- Windows 10 or 11, 64-bit, a Direct3D 12 graphics card, a CPU with AVX2 and FMA.
- Visual Studio with clang-cl, CMake, Ninja, Python 3; Rust and WebView2 for the launcher.
- The game disc (BCES00484, v02.00), copied to the PC, and its 1.06 update: the six packages
  `DATA000-005.PKG` of the disc's `INSDIR`, or the same six packages, 1.01 to 1.06, from PlayStation's update server.
- [RPCS3](https://rpcs3.net/) to install the update and decrypt `EBOOT.BIN`, and the PS3 firmware
  (`libsre.prx`, `dev_flash`).
- Optional: an LGPL "shared" build of FFmpeg 8 (movies) and the signed DLLs of the AMD FidelityFX
  SDK 2.4.0 (frame generation, FSR anti-aliasing) and of the Intel XeSS SDK 3.0.2 (its frame generation);
  see [toolkit/NOTICE.md](toolkit/NOTICE.md).
- Optional: the sources of [SDL 2](https://github.com/libsdl-org/SDL/releases) (2.32.10), for the
  controllers that are not Xbox-type; without it the exe reads XInput controllers only.

The folders are expected side by side:

```
Recomp\
├── ps3recomp\     the toolkit, with our changes
├── .venv\         the Python environment of the tools
├── tools\rpcs3\   RPCS3 portable
└── MotorStorm\    this repository
```

**The step-by-step guide is [BUILDING.md](BUILDING.md)**: tools, files to prepare, translation, build, first run. In
short, once the files are in place:

```
python scripts\prepare_106.py --check
python scripts\prepare_106.py
port\build.bat configure
port\run.bat
```

If your folders are not the ones above, write them in `port\local_paths.bat` (model: `port\local_paths.example.bat`).

The guide covers the 1.06 build, the one the port runs. The disc's v02.00 build (`PORT_DISC=1` before `build.bat` and
`run.bat`) has no such single command: part of its sound code was captured from a running game. The addresses and
structure offsets that differ between the two are in `port\title_addrs.h`. The scripts of the guide work from any
folder; the measuring and debugging ones in `scripts\` still carry the paths of the machine the project was born on
(`I:\Projets\Recomp`, `F:\Jeux\PS3`, `E:\ms_perf`).

## Movies, and a smaller copy of the game

**Playing the movies.** The game decodes its movies (XVID picture, AC-3 sound) through the
console's decoders; the port hands that work to FFmpeg, loaded at run time. Get an LGPL "shared"
build of FFmpeg 8 (for instance from [BtbN's builds](https://github.com/BtbN/FFmpeg-Builds)),
give its `include` folder to the build (`port\build.bat` says where it looks) and put
`avcodec-62.dll`, `avutil-60.dll` and `swresample-6.dll` beside the game's exe. FFmpeg is not part
of this repository. `PORT_PLAY_VIDEOS=0` goes back to the short clip; START skips a movie.

**Why the game is so big.** Of the ~21 GB of the disc, 16 GB are the folder
`PS3_GAME\USRDIR\ui\video`: 56 movies, each in three variants (`_60`, `_50`, `_3d`) at 13 to
20 Mbit/s. The port only ever reads the `_60` one.

**Making it smaller**, in three steps. You need `ffmpeg.exe` (same FFmpeg build) and a graphics
card with an H.264 encoder (NVIDIA by default: `--encoder` picks another one).

1. Re-encode the 56 `_60` movies to H.264 (about six minutes; 5.6 GB become 2.8 GB):

   ```
   python scripts\video_convert.py "<game>\PS3_GAME\USRDIR\ui\video" "<game>\recomp\video" --ffmpeg <path to ffmpeg.exe>
   ```

   Only the picture is re-encoded. Each result is an AVI of the same structure as the original:
   the sound tracks (up to nine languages), the subtitles and the chunk order are copied as they
   are, which is why the script writes the file itself instead of letting FFmpeg do it. `--cq`
   sets the quality (default 24, lower = bigger and closer to the original).
2. Check that the game plays them: the port uses `<game>\recomp\video\<name>.avi` instead of the
   disc's file whenever it exists (the log says `[port] video: ... -> /dev_bdvd/recomp/video/...`).
   `PORT_VIDEO_CONVERTED=0` ignores them.
3. Move `PS3_GAME\USRDIR\ui\video` out of the game folder, to a backup you keep: the game no
   longer needs it. The folder then weighs about 8.6 GB instead of 24.

`scripts\slim_copy.ps1 -Out <new folder>` does the same for a second copy (another PC of a LAN
game): it copies the game folder without `ui\video` and adds the re-encoded movies, leaving the
source untouched. `scripts\vfs_link_copy.ps1` builds such a copy out of links, in a second, to
try the result before moving anything.

Keep the original movies somewhere: the re-encoded ones are a lossy copy, and a later, better
conversion can only start from the originals.

## Credits

- [ps3recomp](https://github.com/sp00nznet/ps3recomp) (Ned Heller / sp00nznet, MIT): the
  recompilation toolkit and its runtime.
- [motorstorm-apocalypse-pc](https://github.com/millennium-h4x0r/motorstorm-apocalypse-pc)
  (MIT): another port of the same game, where the local-register lifter comes from.
- [AMD FidelityFX](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK): FSR 1.0, FSR 3.1
  anti-aliasing and frame generation.
- [Intel XeSS](https://github.com/intel/xess): XeSS Frame Generation and Xe Low Latency.
- [SDL 2](https://github.com/libsdl-org/SDL) (zlib): the controllers that are not Xbox-type.
- [RPCS3](https://rpcs3.net/): decryption and behaviour reference.

What we took from them is listed in [toolkit/NOTICE.md](toolkit/NOTICE.md).

## License

Our code is under the MIT License ([LICENSE](LICENSE)). The project's working notes (journal,
per-topic docs) are not published: code comments that point to `docs\` or `CLAUDE.md` refer to
them.

MotorStorm and the MotorStorm: Apocalypse logo are trademarks of Sony Interactive Entertainment;
the logo is shown here only to identify the game and is not covered by the MIT License. This
project is not affiliated with Sony or Evolution Studios.
