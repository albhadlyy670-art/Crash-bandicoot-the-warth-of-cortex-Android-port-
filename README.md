<p align="center">
  <img src="assets/branding/nuworld-icon.svg" width="144" alt="NuWorld">
</p>

<h1 align="center">CrashWOC: NuWorld</h1>

<p align="center">
  A native PC port of <i>Crash Bandicoot: The Wrath of Cortex</i> (PS2)
</p>

<p align="center">
  <a href="#download">Download</a> ·
  <a href="#first-startup">First startup</a> ·
  <a href="#settings">Settings</a> ·
  <a href="#movement-beta">Movement Beta</a> ·
  <a href="#contributing">Contributing</a> ·
  <a href="#building">Building</a> ·
  <a href="https://discord.gg/kmCPpW4KvJ">Discord</a> ·
  <a href="https://github.com/denzi-gh/crashwoc-decomp-ps2">Decompilation</a>
</p>

<p align="center">
  <a href="https://github.com/denzi-gh/crashwoc-nuworld/releases"><img src="https://img.shields.io/endpoint?url=https%3A%2F%2Fdenzi.dev%2Fapi%2Fdownloads%2Fdenzi-gh%2Fcrashwoc-nuworld&style=flat-square" alt="downloads"></a>
  <a href="https://github.com/denzi-gh/crashwoc-nuworld/stargazers"><img src="https://img.shields.io/github/stars/denzi-gh/crashwoc-nuworld?style=flat-square&color=0084ff" alt="stars"></a>
  <a href="https://github.com/denzi-gh/crashwoc-nuworld/releases/latest"><img src="https://img.shields.io/github/v/release/denzi-gh/crashwoc-nuworld?style=flat-square&label=release" alt="release"></a>
  <img src="https://img.shields.io/badge/platform-Windows%20%7C%20Linux-0084ff?style=flat-square" alt="platform">
  <a href="https://discord.gg/kmCPpW4KvJ"><img src="https://img.shields.io/badge/discord-join-5865F2?style=flat-square&logo=discord&logoColor=white" alt="discord"></a>
</p>

---

NuWorld is not an emulator or a static recomp. It runs the game's own code, rebuilt from the
[decompilation](https://github.com/denzi-gh/crashwoc-decomp-ps2), natively on PC. It contains no game data: you
need your own copy of the game.

| Region | Release | Version | Serial |
|---|---|---|---|
| PAL | Original | v1.03 | SLES-50386 |
| PAL | Platinum | v2.01 | SLES-50386 |
| USA | Original | v1.00 | SLUS-20238 |
| USA | Greatest Hits | v1.01 | SLUS-20238 |

## Features

- N. Hanced Movement for Crash, Coco and every vehicle, tunable in the game, or the original movement; profiles to
  save and share your tuning
- 60 Hz on every disc, any aspect ratio, frame interpolation, draw distance up to 400 %
- Window, fullscreen and borderless, resolution scale, MSAA, enhanced gems and relics
- Remappable gamepad and keyboard, rumble, button prompts
- Autosave next to 100 manual slots, readable saves, import from and export to PCSX2 memory cards
- Air indicator, boss health, camera stability, longer time trial names, the loading minigame in the hub
- Wi-Fi LAN multiplayer for phones on the same network: two-screen co-op and synchronized races
- Mods: moon jump, super moves and infinite lives, switched on in the title menu and kept in `mods.toml`

## Download

Get the latest build from [Releases](https://github.com/denzi-gh/crashwoc-nuworld/releases/latest).

| Platform | Package | Start |
|---|---|---|
| Windows (x64) | `CrashWOC-NuWorld-v…-windows-x64.zip` | `NuWorld.exe` |
| Linux (x86_64) | `CrashWOC-NuWorld-v…-linux-x86_64.tar.gz` | `./NuWorld` |

- Windows: the exe is not signed, so Windows may warn about an unrecognised app: *More info*, then *Run anyway*.
- Linux: needs glibc 2.35 or newer (Ubuntu 22.04 or later) and OpenGL 3.3.

## First startup

On the first start NuWorld asks for your disc image (`.iso`, or `.bin`/`.cue`), checks it and imports it. After that
the game starts right away.

### Data folder

Settings (`settings.toml`), saves, screenshots and the log (`nuworld.log`) are kept in

| | |
|---|---|
| Windows | `%APPDATA%\crashwoc-nuworld\` |
| Linux | `~/.local/share/crashwoc-nuworld/` (`$XDG_DATA_HOME`) |

## Settings

| Key | |
|---|---|
| F1 | Menu: settings, gameplay, saves, N. Hanced Movement, help |
| F2 | Crash's movement (F3 to F10: Coco and the vehicles) |
| F11 | Fullscreen |
| F12 | Screenshot |
| Ctrl+V | Apply a copied movement profile |

Changes are saved to `settings.toml`.

> [!NOTE]
> The settings menu is a debug menu. Proper in-game settings screens come with v1.0.

## Mods

The title screen has **MODS** between *New Game* and *Load Game*: open it and switch any mod on or off, `BACK` or
triangle returns. Each row says `ON` or `OFF` and the choice is kept in `mods.toml`, next to `settings.toml`; an
existing file without a key leaves that mod off.

| Mod | What it does |
|---|---|
| Moon Jump | falling is slower, so every jump hangs longer and lands softer |
| Super Moves | the double jump, super spin and air slam are always available |
| Infinite Lives | the lives counter stays at 99 |
| Noclip | the stick walks through walls and floors at twice walking speed, cross and square rise and sink |
| Plane | cross + square takes off in the game's own glider, anywhere, and lands again |
| Atlas Ball | cross + triangle rolls him into the game's atlasphere, anywhere, and back out |
| Nitro Bazooka | the fruit bazooka fires green TNT that blasts a nitro's own radius where it lands |

**Plane** flies with the glider's own controls and the glider's own chase camera: the stick steers, the
pitch eases, L1/R1 barrel rolls, and cross + square brings him down where he is. Nothing takes the plane:
scenery, the ground and the level's own walls are flown straight through, and no hit costs a life — he
only comes down when you ask. The flying levels keep their game and take no take-off.

**Atlas Ball** is the game's atlasphere: the stick rolls it, ground and ramps are the ball's own physics,
and cross + triangle drops him back on his feet where he is. Like the plane, nothing in the level can
take a life off him while he is in it. Both vehicles' bodies come out of `chars.dat` the first time you
use them, so they show in levels whose model list has neither.

**Nitro Bazooka** keeps the bazooka's aiming and reach: the shot flies as a crate of green TNT, spun in
the air in place of the fruit, and where it lands it goes off like a nitro crate - the game's own kaboom,
sound and camera judder, then its crate and creature hits at a nitro's radius.

Mods are local to the phone that has them on and nothing about them is sent in co-op: the other player simply sees
your jumps and your plane, and the lives counter each phone holds at 99 is its own player's.

## Wi-Fi LAN multiplayer

Players on the same Wi-Fi network can join each other; nothing goes over the internet and there is no account or
server. One phone hosts, the others join it.

Open the menu (F1, or the **F1** button at the top of an Android screen), then **Multiplayer → Wi-Fi LAN**:

| | |
|---|---|
| Your Wi-Fi IP | The address the other phones use when a scan does not find you |
| Host Co-op | Two Crashes in the level: each phone plays its own, with its own camera |
| Host Race | Every phone races its own Crash; the host picks the level and starts |
| Scan for games | Lists the hosts announcing on this network |
| Join | Connects to the host picked in the list, or to the IP typed in |

**Co-op** gives every phone its own screen: each phone runs the level, with its own camera on its own Crash, and
the other player's Crash beside it. Each phone owns its own Crash and tells the other one where it is and what it
is doing, so the two screens show the two players in the same places instead of drifting apart. Both players run,
jump, spin, break crates and take hits with the game's own movement code.

The world is shared: a crate either player breaks breaks on both phones, a checkpoint either player takes becomes
both players' respawn, and enemies either player kills go on both. Gems and crystals count for both, including the
ones from a level only one of you played, so both saves show them - and a player who joins later is sent the
whole save's progress, finished levels and gems included, so the two phones agree on the statistics.

Each player picks their own level (the host does not move the guest anywhere), and the warp room is shared: stay
there and you can run around together. In the same level you see each other; in different levels you simply do not
see each other until you meet again.

The camera is the game's single camera and it follows the Crash in *your* hands, so nothing pans away from you:
the other player's Crash is leashed to yours, and when it is left behind or knocked out it comes back beside you
(its deaths cost nobody a life). You see them spin when they attack with square, and in a vehicle level you see
them riding their own vehicle - the cart, the plane, the board, whichever the level gives you - because the
port draws the other player's vehicle itself. A boss you are fighting shows the same health bar on both
phones: the bar is the lower of what either of you has taken off it. Each phone's own Crash is the level's
Crash, and the other player's is Crash too (Coco beside Crash when the level loaded her, so the two are easy to
tell apart). It works in the warp room and in the vehicles too.

Co-op is two players: a second guest joins the game but the Crash drawn beside you is the last one to report.

**Race** sends the host's level to every phone, waits for each one to load it, counts three seconds down together
(the pads are held until zero), then shares progress and arrival times, shown in the panel's standings.

Troubleshooting: everyone must be on the same Wi-Fi (not one phone on mobile data), guest mode needs UDP port
`47821` open on the router's firewall, and a router with **client isolation** or a **guest network** hides the
hosts from the scan - turn that off, or type the host's IP in by hand. Give a phone a name on the same panel so the
other players recognize it (`[multiplayer] name` in `settings.toml`).

## Movement Beta

Tune your movement and share it as a profile: F1 > N. Hanced Movement > Profiles.

<p align="center">
  <img src="docs/images/movement-profiles.png" width="600" alt="The Profiles window">
</p>

- **Save** and **Load** your own profiles, **Copy** or **Export** them to share.
- **Copy** on a movement panel copies only that character.
- **Ctrl+V** in the game applies a copied profile. A Coco profile changes only Coco.
- **Drop** a profile file onto the window to import it.

<p align="center">
  <img src="docs/images/movement-profiles-apply.png" width="373" alt="Apply a copied profile">
  <img src="docs/images/movement-profiles-import.png" width="404" alt="Import a dropped profile">
</p>

## Feedback

Found a bug, or something about the movement feels wrong? Open an issue with one of the
[forms](https://github.com/denzi-gh/crashwoc-nuworld/issues/new/choose) (Beta Feedback, Bug report, Crash / freeze, ...).
In the game, F1 > Help opens them and copies your system info for the report. Updates are posted on
[Discord](https://discord.gg/kmCPpW4KvJ).

## Contributing

Pull requests are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md) first: it covers the setup, where a change goes
and the rules for AI use. Everyone follows the [Code of Conduct](CODE_OF_CONDUCT.md).

## Building

Needs Clang, CMake 3.25+, Ninja and Python 3.11+. Platform details are in [CONTRIBUTING.md](CONTRIBUTING.md#setup).

```sh
git clone --recursive https://github.com/denzi-gh/crashwoc-nuworld.git
cd crashwoc-nuworld
cmake --preset release
cmake --build --preset release
```

## Credits

- [Kenney](https://kenney.nl) Input Prompts (CC0)
- Atkinson Hyperlegible (SIL OFL)
- [SDL3](https://libsdl.org)
- [Dear ImGui](https://github.com/ocornut/imgui)
- SPU2 interpolation table and reverb filter from [PCSX2](https://pcsx2.net)

## License

GPL-3.0, see [LICENSE](LICENSE).

NuWorld is a fan project. It is not affiliated with or endorsed by Activision or Traveller's Tales.
