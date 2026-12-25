# How Onyx Shell works and why

<p><b>English</b> · <a href="architecture.uk.md">Українська</a></p>

This covers only the system side: the processes, how they talk to each other, sleep, the lock screen and switching between a game and the menu. The [README](../README.md) describes the interface.

Every decision below came from logs on a real console, not from theory. Atmosphère 1.12.3 (Kefir), firmware 23.6, emuMMC.

## Four parts

| Part | Where it lives | What it does |
| --- | --- | --- |
| `onyxcore` | HOME menu slot `0100000000001000` | HOME itself: a system applet. The core (`core/source`) takes HOME, sleep and power from the system, starts games and decides who has the screen. The menu (`source/`, NanoVG on deko3d) is a separate thread of the same process. |
| `onyxshell.nro` | `sd:/config/onyxshell/` | Only the menu's resource container: fonts, icons, shaders and onyxforward in its romfs. It has no code of its own. |
| `onyxloader` | Mii editor slot `0100000000001009`, or code in the Album slot | Loader for `.nro` programs (hbmenu, programs from the Homebrew tab) in a library applet window. |
| `onyxoverlay` | system overlay slot `010000000000100C` | Layer above everything: control panel, lock screen, black cover, transition cover, game launch screen. Its own CPU renderer in a 14 MB heap. |

### Why the menu lives in the core (since 1.0.377)

Up to 1.0.376 the menu was a separate process: the core opened it as a library applet through onyxloader and closed it before every game. HOME started the menu again each time, in about a second.

Now the menu is a thread of the core and never closes. HOME from a game shows it in 26–66 ms because it is already ready.

- **Memory.** The process heap is 64 MB (the menu really uses 16–19 MB). One custom background may take up to 34 MB: the need is computed from the file header before decoding (`source/bg_probe.hpp`), files are decoded one at a time, and a file that doesn't fit stays in the list but can't be chosen. Video memory is not in the heap but in a separate graphics arena (`source/gfx_arena.cpp`): pages are taken with `svcMapPhysicalMemory` and given back to the system. This needs `system_resource_size` in `core/onyxcore.json` (without it: `0xFA01`). At start the process uses ~105 MB.
- **Priority.** The core's main thread runs at `0x20`, above a game's usual `0x2C`; the menu thread stays at `0x2C`. At equal priority Hades kept CPU core 0 busy for 12–16 s while loading, and the core's log showed it standing still all that time. The core sleeps almost always, so games don't notice.
- **Safety net.** Two failed starts in a row (`boot_guard`), a menu that didn't come up (its thread ended) or isn't ready in 25 s bring back the stock menu. The console is never left without HOME.

### Why onyxloader loads homebrew

The core can't run an `.nro` in another process by itself. So onyxloader opens it in its own window: the system starts it like any applet, and it reads the `.nro` from the card and hands over control. On plain Atmosphère the core hands the loader's code to the system itself through the Album slot, only while the window is being created. On Kefir that doesn't work, so there the loader stays in the Mii editor slot and the Mii editor is unavailable.

### Why a separate overlay

The lock screen, control panel and covers must appear instantly and above the game. A cold menu start takes about a second, while the overlay is always running. The stock overlay is replaced completely. It renders on the CPU: a GPU renderer doesn't fit in 14 MB next to the frame buffers.

## How the parts talk

- **Core ↔ menu:** queues in process memory (`source/uiport.cpp`), message format in `source/homeipc.hpp`. Fixed-size `Msg` messages: events from the core (HOME, sleep, wake) and commands from the menu (start a game, return to the game, sleep).
- **Signals between core, menu and overlay:** service ports (`source/ports.hpp`). Connecting to a port is the signal itself, no data is sent.
  - **Why a bare handle.** We connect with `smGetServiceOriginal` + `svcCloseHandle`, not `smGetService` / `serviceClose`. Those send requests and wait for the other side to accept the session. Two processes knocking on each other hung forever (1.0.242).
  - **Why check first.** We check that a service exists with `AtmosphereHasService`. A plain `smGetService` to a missing service (for example, with the stock overlay installed) waits forever.
  - **Core permissions.** Every port the core receives must be listed in `core/onyxcore.json` → `service_host`. Otherwise sm refuses (`0x1015`), and every sleep lost 0.4 s waiting (1.0.235).
- **Menu sounds.** Only a process in the qlaunch slot can open the stock menu's sound archive. So the core copies `qlaunch.bfsar` to the SD card, and the menu and overlay read the copy.

## The menu freezes before a game

Before a game starts or resumes, the menu doesn't close but freezes (`App::park`): it fades out audio, closes the time and capture services and the network, draws no frames and waits for the GPU to finish. Only then does the core give the screen to the game. Freezing takes 100–300 ms. HOME shows the menu again.

A living menu hung the console twice before (1.0.258: the whole system after sleep; 1.0.259: the overlay after wake). Back then the menu was its own applet window hidden behind the game, and the system gave it the foreground. Now the menu has no window of its own: the core itself is always in front, and the menu only draws into its layer.

### Heavy system windows: graphics are released completely

Album didn't show while the menu's deko3d device was alive (memory, foreground, the screen layer and who opens the window were each ruled out). So before Album the menu releases its graphics completely (`gfx::release`): device, queues, pools and NanoVG, and gives the graphics arena pages back to the system. After the window it brings everything back (`gfx::acquire`) and resets textures: each has a generation (`gfx::generation`), stale ones are not drawn. Release takes ~30 ms, acquire ~80 ms. While Album is open the menu holds ~51 MB and Album gets ~400 MB.

`album: 0x5D59` in the log means "closed with HOME", not "didn't show".

Light windows (controllers, keyboard, profile) open over the living menu.

## Switching between game and menu

Rule: the screen is never empty. Whatever goes away does so under something already drawn.

- **Game to menu (HOME).** The overlay fades the screen to black over the game (`COVER`) and answers `COVERED`. Only then does the core take the screen and show the menu. The menu reports `Ready` after its first shown frame, and the cover fades out.
- **Menu to game.** The core creates the game, the overlay covers the menu with black, and at the same time the menu itself fades to black and freezes: the system keeps its last frame on screen until the game draws its first. The game starts only once the menu no longer draws.
- **HOME input.** The core handles both short presses and holds. In the menu, a raw HID event waits for a quick release or a system message. The overlay forwards holds to the core and handles them locally if the core is unavailable.
- **Who has the screen.** Messages 1 and 2 tell the core whether it's in the foreground. The core gets them and forwards them to the menu.

## Sleep

### Never sleep with a suspended game while our menu is on screen

Sleeping with the menu on screen and a suspended game behind it fails once every few sleeps. The screen goes off, wake (message 26) never comes, new attempts get `0x3E880`, and services stop answering. We never found out why. Sleeping with the game on screen has never failed.

So sleep from the menu while a game is running goes like this:
1. The overlay shows black at once (`LOCK`).
2. The menu freezes.
3. The core brings the game back and waits for message 2 that it's on screen.
4. After 0.5 s, once the switch has settled, the console sleeps.

After wake the menu shows again.

### Sleep from a game: pause first, then sleep (1.0.263)

With the lock screen on and a game on screen, the core doesn't put the console to sleep straight from the game:
1. The overlay covers the screen with black at once (`LOCK`).
2. The core takes the foreground, and the game pauses exactly as it does for HOME.
3. Once the system confirms with message 1 (or after 1.5 s), the console sleeps. Only the core is in front then, with the menu frozen.

Why: before, the game went to sleep on screen and was paused under the lock screen only after wake. It lost the screen at the very moment it was resuming from sleep. Silksong hung for good from this: silence, a frozen frame, and returning from the menu didn't help. Other games coped. Silksong always copes with a HOME pause, and to the game sleep now looks exactly like HOME and back.

### Sleep from the lock screen happens at once (1.0.262)

On the lock screen the game is already paused, only the core is in front and the menu is closed. Before, the core brought the game back before every sleep here too. Now the console sleeps at once, as the stock menu does.

The rule in the first section is only about our menu being on screen: sleeping with just the core in front and the game paused has been tested on the console. If the menu is starting under the lock screen, the route through the game is kept.

### Details

- **Overlay quiet.** Before sleep the core asks the overlay to go quiet (`QUIET`): hide the panel, close audio, release buttons. It sleeps on the `QUIET_OK` answer, or without it after 0.4 s.
- **Transition layer.** Before a sleep with the lock screen on, the core resets the transition layer (`appletInvalidateTransitionLayer`), otherwise the game's last frame flashed before the lock screen.
- **Repeated presses.** A second press while the system is already going to sleep is refused with `0x3E880`. Treating that refusal as "no sleep" is wrong: the lock screen disappeared and a black screen was left. So no new sleep requests are sent for 10 s after a sleep starts.

## Lock screen

The overlay draws the lock screen, not the menu. The menu is frozen at that moment, and the lock screen must be there the moment the console wakes.

1. **Before sleep.** The overlay covers the game with black, and the game pauses.
2. **After wake.** The lock screen appears on that black, and the overlay takes the buttons.
3. **Game pause.** The game has been paused since before sleep (see "Sleep from a game"). If the lock screen comes on another way, the core takes the foreground here.
4. **Unlock.** Three presses. Then the core brings the game back, and as soon as message 2 arrives the overlay removes the lock screen (`LOCK_END`).

Without our overlay (with the stock one installed), the menu shows the lock screen.

## Updates

The menu checks the latest GitHub release once a day, at start and whenever it comes back on screen (`source/update.cpp`), over HTTPS through the system `ssl` service, with the console's own certificates. A newer version is downloaded in the background into `config/onyxshell/update/`, and every file is checked against the SHA-256 digest from the GitHub API. The pill next to the avatar then says **Update available** and opens a window with the changes, taken from the release description (`source/notes.hpp`: the bold start of each item, and the Ukrainian list from the `<!-- uk … -->` comment). Nothing changes until **Update**: then the files move into place and the console restarts.

- The core with the menu (`exefs.nsp`) takes effect after the restart. The resource container is open while the menu runs, so it goes in as `onyxshell.nro.new`, and the core swaps it in before the menu first shows. If the menu doesn't come up with it, the core restores the previous one (`onyxshell.nro.previous`).
- The overlay, the loader in the Mii editor slot and the switcher are replaced only where they already exist: a console that kept the stock overlay keeps it.
- All parts come from one release and are installed together, then the console restarts. The core and the menu always run from the same version: they share the message format.

## Diagnostics

- **Logs.** `shell.log` (core and menu), `overlay.log`, `loader.log` in `sd:/config/onyxshell/`. At console start a log over 512 KB becomes `*.old.log` and the older one is deleted.
- **Watchdogs.** Separate threads in the core, menu and overlay log when the main loop has been stuck for over 2 s, and at which step. If all three are silent, the whole system hung, not our process. During sleep the overlay watchdog always reports a stop, and that's normal. The menu watchdog stays silent while the menu waits on purpose: frozen or under an open system window (`sys::waiting`).
- **Core model.** `python core/sim/run.py` builds the real core code on a PC together with a model of the system: sleep, HOME, lock screen, games and menu crashes in random order. It catches an empty screen, a skipped lock screen, two menus at once and sleep with a suspended game while the menu is on screen. Its rules come from console logs. Run it after every core change.

## Known limits

- **Kefir.** The Kefir updater deletes `contents/0100000000001000` and `contents/010000000000100C`. Reinstall Onyx Shell after a Kefir update.
- **onyxforward.** Every start logs `onyxforward title conflict or different version`: the installed Onyx Box program has a conflicting title ID.
- **First menu start.** When the console powers on, connecting the menu to its services takes 430–500 ms (later starts of the old menu took 15–25 ms): some services are still coming up. Which one hasn't been measured.
- **Kefir Hub closed from the menu** sometimes crashes in its own code (2345-0038, `sphaira + 0x4bb0dc`); this happened before 1.0.377 too.
