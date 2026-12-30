# Building the port (1.06)

## The easy way: the launcher does it

1. Copy your disc (BCES00484) to the PC, whole: the folder with `PS3_GAME` in it, `PS3_GAME\INSDIR` included (the 1.06
   update is there). If your copy has no `INSDIR`, the launcher offers two ways: choose the folder that holds the six official update
   packages (1.01 to 1.06, whatever their names), or let it download them from PlayStation's update server (685 MB).
2. Download the [PS3 firmware](https://www.playstation.com/en-us/support/hardware/ps3/system-software/) (`PS3UPDAT.PUP`).
3. Extract the two files of the [latest release](https://github.com/nynjardin/motorstorm-apocalypse-recomp/releases/latest)'s
   zip, `Launcher.exe` and `install_game.ps1`, into the game's folder, beside `PS3_GAME`. Start the launcher, and in **Files**
   choose the firmware and press **Install**.

It needs Windows 10 or 11 (64-bit), 16 GB of memory (8 works, slower), about 5 GB on the drive for its work folder, and Microsoft's C++ build
tools (3 to 6 GB more on the Windows drive), which it installs if you let it. It downloads the other tools itself, has RPCS3
install the firmware and the update and decrypt two files, translates the game, builds it and puts it in the folder. If it
stops on an error, press **Try again**: it goes on from there. The details are in `install.log`, in the work folder.

The same without the launcher:
`powershell -ExecutionPolicy Bypass -File scripts\install_game.ps1 -GameDir <folder> -Firmware <PS3UPDAT.PUP> -InstallTools`
(without `INSDIR`, add `-UpdateDir <folder>` or `-DownloadUpdate`)

The rest of this page is the same thing by hand, for those who want to change the code.

## By hand

From your own disc to a running game. Count half a day the first time, most of it installing tools; the translation
takes about five minutes and the first build about twenty.

Nothing here downloads the game: you need the disc **BCES00484** (Europe, v02.00) and its **1.06 update**. Other regions
have other addresses and will not work.

## 1. The folders

Everything sits side by side in one folder, here `Recomp` (any drive, about 15 GB free, no accents in the path):

```
Recomp\
├── MotorStorm\        this repository
├── ps3recomp\         the toolkit, with our changes (step 3)
├── .venv\             Python environment (optional)
├── tools\rpcs3\       RPCS3 portable, with the firmware and the update installed (step 4)
├── game_disc\         the game's folder, the one that holds PS3_GAME
├── ffmpeg\            optional: movies (include\ and bin\ of an LGPL "shared" build of FFmpeg 8)
└── sdl2_install\      optional: PlayStation / Switch controllers, steering wheels (made by port\build_sdl2.bat)
```

If yours are elsewhere, copy `port\local_paths.example.bat` to `port\local_paths.bat` and write your folders in it. The
build, the run scripts and the Python scripts all read it.

## 2. The tools

- Windows 10 or 11, 64-bit; a CPU with AVX2 and FMA; 16 GB of memory at least (32 is better).
- Visual Studio 2022, Community or Build Tools, with "Desktop development with C++" **and** the individual component
  "C++ Clang tools for Windows". CMake and Ninja come with it.
- Python 3.10 or later, on the PATH or in `Recomp\.venv`.
- Git.

## 3. The toolkit

In `Recomp`, in a Git Bash or a command prompt:

```
git clone https://github.com/nynjardin/motorstorm-apocalypse-recomp MotorStorm
git clone https://github.com/sp00nznet/ps3recomp ps3recomp
cd ps3recomp
git checkout de4f090328ea08bef6b2f15caec0b85e343a7ece
git apply ..\MotorStorm\toolkit\ps3recomp_local.diff
xcopy /E /Y ..\MotorStorm\toolkit\new_files .
```

The commit is the one written in `toolkit\BASE.txt`: a newer ps3recomp does not take the diff. (Git's "whitespace errors"
warnings are harmless.)

## 4. Your files

With [RPCS3](https://rpcs3.net/):

1. install the PS3 firmware (`rpcs3.exe --installfw PS3UPDAT.PUP`);
2. install the update: the six packages `DATA000.PKG` to `DATA005.PKG` of the disc's `INSDIR` (or the official ones, 1.01 to 1.06, in
   that order). They give
   `dev_hdd0\game\BCES00484\USRDIR` with `EBOOT.BIN` and `ms3patchv0101.psarc` to `ms3patchv0106.psarc`;
3. decrypt two files (`rpcs3.exe --decrypt <file>`) and put the results here:

| Decrypt | Put the result in |
|---|---|
| `dev_hdd0\game\BCES00484\USRDIR\EBOOT.BIN` (the **update's**, not the disc's) | `MotorStorm\game\BCES00484_106\EBOOT.elf` |
| `dev_flash\sys\external\libsre.sprx` | `MotorStorm\game\firmware\libsre.prx` |

Check, from `MotorStorm`:

```
python scripts\prepare_106.py --check
```

Every line must say `ok` (`absent` = optional).

## 5. The translation

```
python scripts\prepare_106.py
```

It runs the five steps in order, and stops at the first one that fails:

| Step | Script | What it makes |
|---|---|---|
| `ppu` | `lift_title.py BCES00484_106` | the game's PowerPC code, in C++ |
| `hooks` | `func_hooks.py` | the port's entry points in that code |
| `spu` | `lift_spu_106.py` | all the SPU code, `port\spu\` (its log: `work\BCES00484_106\lift_spu.log`) |
| `libsre` | `lift_libsre.py` | the firmware's SPURS library. **Without it the game stays on a black screen** (`unresolved NID 0x8A85674D`, `[libsre] not lifted` in the log) |
| `menus` | `psarc_patch.py --v106` | the port's menus and distance-quality lists |

`--from spu` starts again at a step. The order inside the SPU step, and why, is in the header of
`scripts\lift_spu_106.py`.

## 6. The build

```
port\build.bat configure
```

builds too. Later builds: `port\build.bat`. The exe goes to `port\build106\MotorStormApocalypse.exe` (`PORT_BUILD_106` in
`local_paths.bat` for another folder). After a new translation, run `configure` again.

In the output of the configure step, check these lines:

```
Lifted SPU:      87 image(s)
libsre LLE:      ...\work\firmware\libsre
```

Optional, before `configure`:

- **movies**: an LGPL "shared" build of [FFmpeg 8](https://github.com/BtbN/FFmpeg-Builds) in `Recomp\ffmpeg`, and
  `avcodec-62.dll`, `avutil-60.dll`, `swresample-6.dll` of its `bin` beside the exe. Without them the movies are skipped;
  the game folder must still have its `PS3_GAME\USRDIR\ui\video` files, or the screen stays black after the warnings;
- **controllers other than Xbox-type, and steering wheels**: the sources of [SDL 2.32.10](https://github.com/libsdl-org/SDL/releases), then
  `port\build_sdl2.bat <their folder>`.

## 7. Running it

`port\run.bat`. The first launch copies the update's archives (610 MB) to `port\data`, then compiles the game's shaders
(about a minute). The log is `port\run106.log`.

For a game folder that runs on its own, with the launcher: `launcher\build.bat` (needs Rust), then
`scripts\deploy_game.ps1`.

## If it does not work

Open an issue with the line of `prepare_106.py --check` that is not `ok`, or the end of `port\run106.log`. Never attach
the exe, the `EBOOT`, or anything from `work\` or `port\spu\`: they are the game's code.
