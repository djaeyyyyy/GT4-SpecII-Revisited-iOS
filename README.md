# GT4 SpecII Revisited

GT4 SpecII Revisited is a Spec II edition built from this project's `ReSpecII` branch, based on the
NTSC Gran Turismo 4 Online Public Beta. It requires your own compatible disc image, read at runtime;
the repository contains no game data or assets.

**Status: the whole game runs, with gaps.** From power on to the title, Arcade, Gran Turismo mode
with its licenses, events, championships, missions, the garage, shops and saves, 2 Player Battle,
the Replay Theater, Photo Travel and Prologue's School Mode, on macOS. The race step, the
computer drivers and the race rules are the game's own, checked step by step against its program
and against the disc's demonstration runs recorded on a real console. What still differs from the
original is listed in [docs/PLAYING.md](docs/PLAYING.md) "Known problems" and in each area's
"What runs where" in the docs; what comes next in [docs/ROADMAP.md](docs/ROADMAP.md).

## What it adds

All of it is optional.

- Any resolution and aspect ratio, high refresh rates, anti-aliasing (Settings).
- Saved games are files: several games side by side, saved by themselves, no memory card
  questions; export to and import from PlayStation 2 memory card images; a save editor.
- Controllers, wheels with force feedback, modern rumble, remappable controls, clutch pedals and H-pattern shifters.
- Online races in Arcade's Multi-LAN Race, on one network or through session codes; public internet lobbies can be browsed and joined from Online Battle. **Online play needs version 1.0.0-rc1 or newer**; older versions still play offline.
- Mods layered over the disc's files, and texture packs.
- Replay effects and extra views as options.

## Discs

Gran Turismo 4 `SCUS-97328` v1.01 and v2.00 (NTSC-U/C), `SCES-51719` v1.00 (PAL: English, French, German,
Italian and Spanish, chosen at each start as on the console), `SCPS-17001` v1.05 (NTSC-J), `SCKA-30001` v1.00
(Korea), `SCCS-60002` v1.00 (China, Simplified Chinese) and `SCAJ-30007` v1.01 (Asia, Traditional Chinese), and Gran Turismo 4 Prologue `SCPS-15055` v1.01 (NTSC-J) and `SCAJ-20066` v1.00 (Asia, Traditional Chinese). Every disc races at 60 frames a second, the PAL one too. Each release keeps its own
saved games. The Japanese release's own driving rules are still being added (it races on the US release's for now).

## Installing

Download the package for your computer or phone from the [SpecII Revisited Releases](https://github.com/sxdot/GT4-SpecII-Revisited/releases) page. Each
release lists `SHA256SUMS`, and every file carries a build attestation: `gh attestation verify
<file> --repo <owner>/<repository>` checks that it was built by this repository's workflow from the
tagged source. The packages are not signed with a developer certificate, so the first launch
needs one extra step:

- **Windows** (x64): [`gt4r-specii-windows-x64.zip`](https://github.com/sxdot/GT4-SpecII-Revisited/releases/latest/download/gt4r-specii-windows-x64.zip). Unzip it and run `gt4r.exe`. If SmartScreen says
  "Windows protected your PC", choose **More info → Run anyway**.
- **Windows with a PC VR headset** (x64): [`gt4r-specii-windows-x64-vr.zip`](https://github.com/sxdot/GT4-SpecII-Revisited/releases/latest/download/gt4r-specii-windows-x64-vr.zip). New in 0.9.9
  and not yet tried on a headset ([docs/VR.md](docs/VR.md)).
- **macOS** (12 or later, Apple silicon): [`gt4r-specii-macos-arm64.zip`](https://github.com/sxdot/GT4-SpecII-Revisited/releases/latest/download/gt4r-specii-macos-arm64.zip). Unzip it and open
  `gt4r.app`; when macOS blocks it, choose **Open Anyway** in **System Settings → Privacy & Security**. New in 0.9.9.
- **Linux** (x86_64): [`gt4r-specii-linux-x86_64.tar.gz`](https://github.com/sxdot/GT4-SpecII-Revisited/releases/latest/download/gt4r-specii-linux-x86_64.tar.gz). Extract it and run `bin/gt4r`. 3D needs a
  Vulkan driver (Mesa's `mesa-vulkan-drivers` on AMD and Intel, or your GPU maker's), or on
  older GPUs OpenGL ES 3.0.
- **Linux** (arm64, also for Linux VR headsets): [`gt4r-specii-linux-arm64-vr.AppImage`](https://github.com/sxdot/GT4-SpecII-Revisited/releases/latest/download/gt4r-specii-linux-arm64-vr.AppImage).
  Make it executable and run it; without a headset it plays on the screen. New in 0.9.9.
- **Android** (7.0 or later, arm64 or x86_64, with Vulkan): [`gt4r-specii-android.apk`](https://github.com/sxdot/GT4-SpecII-Revisited/releases/latest/download/gt4r-specii-android.apk). Open it on the
  phone or tablet (from the browser's downloads or the Files app) and allow installing apps from
  that source when Android asks. Where Android requires verified developers for apps installed
  this way, use its install flow for unverified apps (in Developer options), or install it from a
  computer with `adb install gt4r-specii-android.apk`. Copy your disc image to the device (or an SD card
  or USB drive), start GT4 SpecII Revisited, tap **Choose a disc image** and pick the image in Android's
  file picker; it is remembered. A v0.9.7 or newer release installs over the previous release and
  keeps your saves and settings. The original v0.2.1 release used a different signing key: uninstall
  that version before installing v0.9.7 or newer. A copy you built yourself is signed with another key: Android won't update it
  with the release's APK, so uninstall it first, which deletes its storage (move the saves out
  through the Files app, "GT4 SpecII Revisited", before).
- **Meta Quest**: [`gt4r-specii-quest.apk`](https://github.com/sxdot/GT4-SpecII-Revisited/releases/latest/download/gt4r-specii-quest.apk). Install it with `adb install gt4r-specii-quest.apk` or
  SideQuest ([android/README.md](android/README.md)). New in 0.9.9 and not yet tried on a headset.
- **iPhone and iPad** (iOS 16 or later): there is no package, because an iOS app has to be signed for the device it
  runs on. Build it on a Mac and install it with Xcode and your own Apple ID; a free account is enough
  ([docs/BUILDING.md](docs/BUILDING.md#ios)). With a free account the installed app stops opening after 7 days:
  installing it again renews it, and your saves and settings stay. Tap **Choose a disc image** and pick the image in
  the Files app's picker: it can be anywhere the Files app reaches (On My iPhone, iCloud Drive, a USB drive, another
  app's folder) and is read where it is, never copied; it is remembered.

On a computer, the first start asks for your disc image: press Enter (or Cross) and choose your
Gran Turismo 4 Spec II image (`.iso` or `.chd`; with the PSP cars patch or without), or drop the file on the window.
No other disc image is accepted.
It is remembered, and later launches go straight to the game. Your saved games and settings are
kept in the app's data folder, not beside the program, so a new version replaces the old one
without touching them. [docs/PLAYING.md](docs/PLAYING.md) has the controls and what works.

`gt4tool`, next to the app, is a command-line tool for the disc's files (texture names for
texture packs, and checks); playing needs only the app. On macOS its first run from a download is
blocked the same way: choose **Allow Anyway** for it in **System Settings → Privacy & Security**,
then run it again.

**Nightly builds**: the [nightly](../../releases/tag/nightly) prerelease holds the newest
`master` that passed its tests, rebuilt each day it changes, for trying fixes before they are
released. It may have bugs the releases don't. It plays online with the releases of its x.y, uses
the same settings and saves, and tells you when a newer release is out, but not about newer
nightlies. On Android, going back from a nightly to an older release means uninstalling first.

Or build it yourself ([Building](#building)); a build from source needs none of the steps
above.

## Building

```bash
git clone --recurse-submodules <this repository>
```
```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
```
```bash
cmake --build build -j
```

Needs CMake 3.21+, a C++20 compiler and SDL 3.4+ (found on the system, else built from
source). The shared engine is the `engine/gt3r` submodule; run
`git submodule update --init` if it is empty. Linux (on the machine or in Docker) and the other
platforms: [docs/BUILDING.md](docs/BUILDING.md). Android phones and tablets:
[android/README.md](android/README.md) (an APK built with Gradle). iPhone and iPad (on a Mac with Xcode, signed with
your own Apple ID): [docs/BUILDING.md](docs/BUILDING.md#ios).

VR headsets (the Meta Quest APK, a desktop build with OpenXR): [docs/VR.md](docs/VR.md).

A locally built package for macOS or Linux (with `SHA256SUMS`): `tools/release/package.sh`.
Published SpecII releases are built by GitHub Actions for Windows, Linux and Android. The app icon
is drawn by `packaging/make_icon.py` (Pillow).

## Running

```bash
build/gt4r "/path/to/your/Gran Turismo 4.iso"
```

Without a path the app asks for the image (or drop it on the window); it remembers the last one.
[docs/PLAYING.md](docs/PLAYING.md) says how to play, the controls, and what works.

Tests: `build/gt4r_tests` runs without a disc; set `GT4R_DISC` to one or more images
(separated by `;`) to also run the tests that read game data.

## Documents

- [docs/PLAYING.md](docs/PLAYING.md): starting, controls, what works, known problems
- [docs/RELEASE_NOTES.md](docs/RELEASE_NOTES.md): what this release has
- [docs/BUILDING.md](docs/BUILDING.md): building on each platform
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): how this sits on the shared engine
- [docs/FORMATS.md](docs/FORMATS.md): the disc's layout and file formats
- [docs/specs/](docs/specs/): the race step, the computer drivers, online play
- [docs/REVERSE_ENGINEERING.md](docs/REVERSE_ENGINEERING.md): ground rules and workflow
- [docs/ROADMAP.md](docs/ROADMAP.md): what is done and what comes next

## License

GT4 SpecII Revisited's own code is released under the [MIT License](LICENSE). The engine and the
third-party components it includes keep their own licenses:
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md), which every package carries.
