<p align="center"><img src="res/MaxDs.png" width="128" alt="larpDs+ logo"></p>

<h1 align="center">larpDs+</h1>

<p align="center">One program to play <b>Nintendo DS</b> and <b>Nintendo 3DS</b> games on Windows and Android.<br>
It uses <a href="https://melonds.kuribo64.net/">melonDS</a> for DS and <a href="https://azahar-emu.org/">Azahar</a> for 3DS.</p>

<p align="center"><a href="README.md">Español</a> · <b>English</b></p>

---

larpDs+ is its own interface (Qt) that loads each emulator as a
[libretro](https://www.libretro.com/) core. Open your library, pick a game and larpDs+ uses the
right engine.

**larpDs+ doesn't include games, BIOS, firmware or keys**, and doesn't download them. Only use
copies of your own games and consoles.

## Features

- **Library** with covers (downloaded automatically from [GameTDB](https://www.gametdb.com/)), DS / 3DS / ★ Favorites tabs, search (Ctrl+F), reload games (Ctrl+R) and play time.
- **Compressed games**: .zip, .7z and .rar (and 3DS .zcci / .zcxi).
- **Save states** in 10 slots, **rewind** (optional) and fast forward at the speed you choose (1.5x to 6x or unlimited).
- **Controller** (XInput / SDL) with configurable buttons:
  - on DS, the left stick also works as the D-pad (can be turned off in Controls);
  - the right stick moves a cursor over the touch screen;
  - **couch mode** (F10) to do everything with the controller.
- **Screens**: several layouts, swapping, a separate window for the bottom screen and filters (LCD, TV…).
- **3DS**:
  - OpenGL or Vulkan, upscaled resolution and stereoscopic 3D (anaglyph, side by side…);
  - HD textures, installing games, updates and DLC (.cia) and amiibo;
  - gyroscope: with the controller's sensors or with right click and drag.
  - **3DS rooms** (Multiplayer → Create room or Direct connection): the games' local wireless with other people, over a local network or the internet (compatible with Azahar's), with a public room browser (the list is maintained by people outside this project);
- **DS**:
  - upscaled 3D (2x to 5x) with the melonDS OpenGL renderer;
  - **local wireless**: open another window as player 2 (Multiplayer → Open another player) to play or trade between two saves, or play **with a phone or another PC on the same Wi-Fi** (Multiplayer → Play with a phone or another PC);
  - **internet** through fan-made servers (Multiplayer → DS Internet): trades, gifts and online play;
  - DSi mode, GBA slot (Pokémon, etc.) and microphone (real, or hold M to blow).
- **Cheats**: Action Replay (DS) and Gateway (3DS).
- **Per-game settings** and automatic **backups** of your save files.
- **Screenshots** (F12) and **MP4 video with sound** (Shift+F12).
- **Discord status**: shows what you are playing, with the cover.
- **Languages**: Spanish and English (Settings → Language).
- **Updates itself**: when it opens it tells you about a new version and installs it without touching your saves.

## Download

[Releases](../../releases) has a ready-to-use ZIP: unzip it and open `larpDs.exe`.
It is portable: saves and settings are kept in the same folder.

Requirements: 64-bit Windows 10/11 and a graphics card with OpenGL 4.3 or Vulkan.

### Android

There is a separate phone app with the same engines: get `larpDs-android-X.Y.Z.apk` from
[Releases](https://github.com/maxere86/MaxDs/releases) and install it. It needs 64-bit (arm64) Android 8 or later and,
for 3DS, a powerful phone. It tells you when there is a new version. More in [`android/`](android/README.md) (Spanish).

## Building and translating

The build steps are in the [Spanish README](README.md#compilar).

To add a language, copy `idiomas/en.txt` to a new file (for example `idiomas/fr.txt`), change
the `# nombre:` line and translate the text after the tab on each line. Run
`py scripts/extraer_textos.py` after changing the program to add the new texts.

## License

larpDs+ is free software under the **GNU GPL version 3** (see [LICENSE](LICENSE)).

It includes or uses:
- [melonDS](https://github.com/melonDS-emu/melonDS): GPLv3;
- [Azahar](https://github.com/azahar-emu/azahar), based on Citra: GPLv3;
- [SDL2](https://www.libsdl.org/): zlib;
- [Qt 6](https://www.qt.io/): LGPLv3, dynamically linked.

Thanks to the melonDS, Azahar and Citra teams: this project wouldn't exist without their work.
