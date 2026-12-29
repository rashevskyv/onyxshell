<h1 align="center">Onyx Shell</h1>

<p align="center">A clean, dark home screen for the Nintendo Switch.</p>

<p align="center"><b>English</b> · <a href="README.uk.md">Українська</a></p>

Onyx Shell replaces the Switch HOME menu. It looks calm: true black for OLED screens, thin lines, one accent color and smooth motion. You get your games, a control panel and the settings people actually use. Nothing else.

![Onyx Shell home screen](docs/home.png)

![Library and navigation tabs](docs/library.png)

*Screenshots of 1.0.384. The covers, titles and profile icon are made up.*

## What it does

- **Your library is the home screen.** Games you played last come first. Homebrew and your collections are tabs that show up when you press L or R. Add the homebrew you play to All games with +.
- **No waiting after a game.** The menu stays ready behind the game, so HOME brings it back at once.
- **Your layout.** One big row, two or three rows, or a grid, with small, normal or large tiles. Each tab can have its own layout and background, and you choose the order of tabs: press − on a tab.
- **Quiet top, dock below.** Your profile and the game you're playing sit top left, the status top right. Album, Kefir Hub, Search, Settings and Power are in a dock under your games. Messages open in a small island next to your profile.
- **Panel over your game.** Hold HOME for volume, brightness, Wi-Fi and headphones. The game doesn't pause.
- **Bluetooth audio.** Hold HOME and open Bluetooth to find and connect headphones or speakers. Press Y on a saved device and confirm with A to forget it. After sleep, Onyx Shell tries to reconnect the last active device.
- **Music while you play.** MP3s in `sd:/music`, with their own volume. The game keeps its sound.
- **Save backups.** Settings → Backups shows every copy and its size, backs up one game or all of them, and can back up games automatically after you close them (off by default). For one game: + on a closed game → Actions → Save data. Same format as DBI and Kefir Hub.
- **Move games between memory and SD card**, manage updates and DLC, set a language per game. Also behind +.
- **Background from a screenshot.** Any Album shot, your own picture or an animated WebP.
- **1080p on a TV**, with volume bars and notifications in the same style.
- **27 languages.** Settings → Shell → Shell language. The texts are in `i18n/<code>.json`; `python tools/i18n.py check` finds missing strings. To change a text without a build, copy the file to `sd:/config/onyxshell/i18n/<code>.json`, edit the text after the colon and restart. The file may hold only the changed lines.
- **Updates itself.** It checks for a new release once a day and downloads it in the background. Then **Update available** shows next to your avatar: open it to see what is new and install.

## Installation

You need Atmosphère on emuMMC. Tested on firmware 23.6 with Atmosphère 1.12.3 (Kefir). Homebrew as a full app also needs signature patches.

**One click (Windows).** Download `onyxshell-<version>.zip` from the [latest release](https://github.com/rashevskyv/onyxshell/releases/latest) and extract it. Start FTP on the Switch (Sphaira or ftpd), run `install.bat`, type the console's IP and restart the Switch. To update, do the same with the new ZIP.

**By hand.** Copy the files and restart:

| File | Where |
| --- | --- |
| `onyxcore.nsp` | `sd:/atmosphere/contents/0100000000001000/exefs.nsp` |
| `onyxoverlay.nsp` | `sd:/atmosphere/contents/010000000000100C/exefs.nsp` |
| `onyxloader.nsp` | `sd:/atmosphere/contents/0100000000001009/exefs.nsp` and `sd:/config/onyxshell/onyxloader.nsp` |
| `onyxshell.nro` | `sd:/config/onyxshell/onyxshell.nro` |
| `onyxshell-switcher.nro` | `sd:/switch/onyxshell/onyxshell.nro` |

**Back to the stock menu.** Settings → HOME menu → Restart to the original menu. To return, open **Onyx Box** in the stock menu (or Onyx Shell in hbmenu) and press A. To remove it completely, delete the three `atmosphere/contents` folders above and `sd:/config/onyxshell`.

## FAQ

**The stock menu came back.** If the menu fails to start twice, it steps aside so the console stays usable. Open Onyx Box in the stock menu or Onyx Shell in hbmenu to turn it back on.

**Kefir, Ultrahand, Tesla?** They keep working. Onyx Shell doesn't touch their files.

**Where is the Mii editor?** Onyx Shell opens homebrew from its slot, so the editor is unavailable.

**Homebrew won't start as a full app.** It needs signature patches. Without them, choose **As applet**.

**USB-C to HDMI shows nothing.** The Switch outputs video only through an adapter that also powers it, like the dock.

**Video as a background?** Convert it to animated WebP: `ffmpeg -i in.mp4 -vf "fps=30,scale=1280:-2" -loop 0 -c:v libwebp_anim background.webp`

**“Too big” on my background?** The menu has little memory, so it won't load files that don't fit. Use up to 1920×1080 for pictures and 1280×720 for animations.

## Building

```sh
pacman -S switch-dev deko3d uam switch-zlib switch-mpg123 switch-sdl2 switch-sdl2_image switch-libwebp
make && make -C core && make -C loader && make -C overlay && make -C switcher
```

The menu draws with deko3d. `make` compiles the shaders in `source/dk/shaders` with uam into `romfs/shaders`, so nothing is compiled on the console. SDL2 is only used to decode images.

`tools/home.py install` builds everything and copies it over FTP. [Onyx Bridge](docs/mcp.md) lets a PC take screenshots and send builds to a running console.

[How the system works and why](docs/architecture.md): processes, sleep, lock screen and the decisions behind them.

`python core/sim/run.py` tests the core on a PC, no console needed. It runs the real core code against a model of the system: sleep, HOME, the lock screen and games in random order. It reports black screens, a skipped lock screen and unsafe sleep. Needs Visual Studio Build Tools.

## License

[GPLv3](LICENSE). Uses [NanoVG](https://github.com/memononen/nanovg) with the [deko3d port by Adubbz](https://github.com/Adubbz/nanovg-deko3d) ([license](source/dk/LICENSE)), [stb](https://github.com/nothings/stb), the Onest font and [libmpg123](https://www.mpg123.de/). 32-bit homebrew runs through hbl32 from [Kefir Hub](https://github.com/rashevskyv/kefir-hub/tree/fc35891e1ec333c96a36bfc2389314bbd16b9bf1/assets/embed/hbl32) ([license](third_party/hbl32/LICENSE.md)).
