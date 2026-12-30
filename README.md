<p align="center">
  <img src="assets/logo.png" alt="AniketosHEN logo" width="180">
</p>

<h1 align="center">AniketosHEN 2.1.3</h1>

<p align="center">
  A PS5 homebrew enabler with a native Toolbox, a Kabuki-style Shell Menu, deep Home and system customization, game folders, payloads, plugins, packages, cheats, overlays and a clean AniketosHEN backend.
</p>

<p align="center">
  <a href="https://github.com/Andrew-dll/AniketosHEN_2.0">github.com/Andrew-dll/AniketosHEN_2.0</a>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/PS5-0070d1?style=flat-square" alt="PS5">
  <a href="LICENSE"><img src="https://img.shields.io/badge/GPLv3%2B-d73a49?style=flat-square" alt="License: GPLv3+"></a>
  <a href="https://discord.gg/xFGK9vnve6"><img src="https://img.shields.io/badge/Discord-Join-5865F2?style=flat-square&logo=discord&logoColor=white" alt="Discord"></a>
  <img src="https://img.shields.io/badge/Backend-C%2B%2B20-00599C?style=flat-square" alt="C++20">
  <img src="https://img.shields.io/badge/ShellUI-Kabuki-8957e5?style=flat-square" alt="Kabuki ShellUI">
</p>

---

## Contents

- [Getting started](#getting-started)
- [Why AniketosHEN](#why-aniketoshen)
- [Features](#features)
  - [Core and system preparation](#core-and-system-preparation)
  - [Shell Menu](#shell-menu)
    - [Console](#console)
    - [Controller](#controller)
    - [Home Screen](#home-screen)
    - [System Look](#system-look)
    - [Overlays](#overlays)
    - [Shell Menu Look](#shell-menu-look)
    - [Keyboard and Debug](#keyboard-and-debug)
    - [AniketosHEN page](#aniketoshen-page)
  - [Home Screen and Library](#home-screen-and-library)
  - [Game Options and Game Information](#game-options-and-game-information)
  - [Game Overlay](#game-overlay)
  - [Toolbox](#toolbox)
  - [Payload Manager](#payload-manager)
  - [Packages and installs](#packages-and-installs)
  - [Plugins and payloads](#plugins-and-payloads)
  - [Cheats and trophies](#cheats-and-trophies)
  - [Connect from PC and Phone](#connect-from-pc-and-phone)
  - [x5Guard](#x5guard)
  - [Controllers, keyboard, mouse and audio](#controllers-keyboard-mouse-and-audio)
  - [Services](#services)
  - [System tools, security and updates](#system-tools-security-and-updates)
  - [Translations and accessibility](#translations-and-accessibility)
- [Media and runtime paths](#media-and-runtime-paths)
- [Configuration](#configuration)
- [Build](#build)
- [Something went wrong?](#something-went-wrong)
- [Community](#community)
- [Credits](#credits)
- [License](#license)

## Getting started

| Console | Firmware |
| --- | --- |
| PS5 | 13.60 (preferred and personally tested) |
| PS5 | 14.00 to 14.42 (kstuff disabled; 14.23-14.42 offsets not console-tested) |
| PS5 | Other firmware with a kernel exploit |

**Preferred firmware: 13.60.** The maintainer owns a 13.60 console and tested AniketosHEN on it.

1. Run the exploit and start the external `elfldr` service on port `9021`.
2. Send `AniketosHEN.elf` through the loader provided by your exploit host.
3. Wait for the utility daemon and the main daemon. `Kstuff-NG` is embedded and starts only when its autoload is enabled in **Payload Manager → Included Payloads**.
4. Open the Toolbox with the **HEN** button on the Home screen, or from **Settings → ★ AniketosHEN Toolbox**.
5. Click the **touchpad** on the Home screen to open the **Shell Menu**.

Startup is serial: `util → kstuff → daemon`. AniketosHEN uses its private `onion_elfldr`-compatible runtime loader on port `9020` for internal launches and keeps port `9021` only for the first hop.

## Why AniketosHEN

- **Complete frontend.** Native Toolbox, Kabuki Shell Menu, Home Screen and System Look customization, folders, game options, overlays and the HEN button menu.
- **Complete backend.** Payload and skill handling, package queue, early plugin loading, embedded services, external drive mounts, clock sync, disc tools and a modular AniketosHEN API.
- **No fallbacks.** Every backend operation has one explicit implementation and reports failures instead of switching silently to another path.
- **Deep system integration.** Live telemetry, fan control, power tools, DualShock 4, Bluetooth headphones, keyboard and mouse, Remote Play and x5Guard.
- **Everything managed in place.** Payloads, plugins, packages, cheats, trophies, saves, files and media from the console or from the Connect web page.

## Features

### Core and system preparation

- Privilege escalation, filesystem remounts and update partition blocking.
- Versioned `config.ini` shared by Toolbox, daemons and ShellUI.
- Critical daemon and utility daemon running separately with restart supervision.
- Plugin runtime with descriptor validation, start, stop and removal.
- SPRX loader for catalog entries, `plugins.ini` rules and per-game plugin folders.
- Early plugin loading at the game entry point.
- Cheat engine for JSON, SHN, MC4 and ShnExt files with runtime toggles and online sync.
- Remote Play pairing and client registration.
- Payload Manager, package queue and HEN Update Manager.
- Connect from PC and Phone web server with approval and paired devices.
- Error reports with IDs scrubbed before storage.
- System language switching.
- HEN button menu and Shell Menu overlay.

### Shell Menu

Opened with a **touchpad click** on the Home screen. It uses the Kabuki style with a card, icon rail, glass focus, animations and system sounds.

#### Console

- **Console information**: name, model, masked serial, IDPS and PSID shown after confirmation, firmware, kernel, processor clocks, disc drive, swap, RAM, disk, uptime and IP.
- **Hidden apps**: restore apps hidden with Hide App, which asks for confirmation and shows where to restore them; filter switch.
- **System tiles**: choose which of PlayStation Plus, PlayStation Store, Discover, All Apps, Welcome and Live TV on PS5 appear on Home; PlayStation Store and All Apps are off by default.
- **Power**: Rest Mode, reboot and power off, with confirmation popups.
- **Fan**: manual temperature threshold, CPU/SoC temperatures and fan duty.
- **Power light**: white, blue and orange.
- **Buzzer** controls.
- **Date and Time**: update now, network source, fake date source and update-at-startup toggle.
- **Disc Player**: close disc player on load and eject disc on load.
- **Services**: FTP, Kernel Log, Web, Shell, Debug, Discord RPC servers and external drive mounting.

#### Controller

- **Light bar**: main and secondary colour, animation selector with immediate preview.
- **Player LEDs**.
- **Light brightness**.
- **Vibration**: intensity and tests.
- **Controller speaker**: mirroring and volume.
- **DualShock 4** options.

#### Home Screen

- **Background**: looping video with optional sound and volume, still picture, shared effects (dim, haze, vignette, edges), PlayStation symbol particles and count, and Where to Show (Home only or Home + System screens).
- **Clock and Date**: clock toggle, reset, hour format, seconds, time text size and colour; date visibility, order, month, weekday, year, separator, text size, spacing and colour, with live preview.
- **Tabs**: Games, Media and up to two custom tabs, per-tab icon (default, chosen glyph or none), rename, show/hide, move, delete and Add tab; Games and Media can be deleted too as long as at least one tab stays, their apps move into the remaining tab, and Restore Default Tabs brings them back.
- **Game Tiles**: tile shape (standard, rounded with corner rounding, circle) and Game Icons with custom icon picker, per-title associations and animated GIF/WebP previews.
- **Folders**: list, create (including empty folders), rename, delete with confirmation, reorder folders and add, remove or reorder games inside them; each folder stays on its Games or Media tab, and Home folder icons combine up to three member app icons with a folder glyph.
- **Profile**: custom avatar, file picker, refresh and status dot (System, Online, Busy, Appear offline) with circular preview and live updates without reloading Home.
- **Import Files**: QR code for the selected media folder.
- **FAQ** for folder paths and supported formats, shown at full opacity without the side preview.

#### System Look

- **Global Theme**: use global theme, theme colour, theme colour animation, animation speed and reset; applies the theme colour across the background, outlines, panels, clock, system icons, logo and Home particles.
- **System Background**: custom system background, also behind Home, glow and particles colour, glow intensity, background animation and speed, System Particles and restore default.
- **Focus Outlines**: custom focus outlines, match system background, outline colour, animation and speed, reset.
- **Interface Panels**: custom panels, panel colour, tint strength, opacity, colour animation and speed, reset.
- **System Icons**: recolour system icons, icon colour, colour animation and speed, reset.
- **Logo and HEN Button**: HEN button icon (Aniketos or Toolbox), custom logo colour and reset.
- **Switches**: switch style selector on the System Look page, shared by the system UI and Shell Menu switches.
- **Custom Font**: enable custom font, font file picker, refresh font list, Import Files QR code and FAQ.

#### Overlays

- **On the Home Screen**: master switch, Shell FPS, Viewport, CPU/SoC temperature, fan speed, RAM usage, free RAM, disk storage, system firmware, uptime, local IP and settings for position, units, text size, refresh delay and FPS precision.
- **In Games**: master switch, monitor bar background and position, game FPS, CPU temperature and usage, all-core CPU usage, GPU temperature and VRAM usage, RAM usage, fan speed and local IP address, with a note that changes apply on the next game start.

#### Shell Menu Look

- Kabuki style settings: Appearance (Menu Theme, Accent Color, Color Animation, Animation Speed, Menu Opacity, Menu Particles, Particle Style, Particle Count, Particle Speed), Text (Text Size, Font Weight), Size and Position (Menu Scale, Menu Width, Side Dots Position, Side Dots Size, Side Dots Curve, Edit Position, Reset Position, Reset Shell Menu Look) and Touchpad Hint on Home.

#### Keyboard and Debug

- **Keyboard**: mouse control of the system UI, glyph key and emoji on the system keyboard.
- **Debug**: DevKit/TestKit System Info overlay and expired banner toggle.

#### AniketosHEN page

- PS5 customization master switch.
- Refresh Home.
- Restart the system interface.
- Restore default settings, with confirmation popup.
- Unload AniketosHEN, with confirmation popup.

### Home Screen and Library

- **PS5 Home folders**: create up to 16 folders with up to 64 titles from the Shell Menu, empty folders included; each folder stays on the Games or Media tab it was built for (its first added app picks the tab); generated folder icons show up to three member app icons with a folder glyph; Remove from Folder from a game's Options menu; folder Delete (with confirmation) from the folder's Options menu; create, rename, edit and reorder folders or reorder games inside them from the Shell Menu.
- **Folder Default library sort** and library search on firmware without a native search.
- Web tiles and game tiles continue to open from inside folders.
- **Title IDs** on Home tiles.
- **Home tabs**: Games, Media and two custom tabs with icons, rename, visibility, deletion, ordering and per-title assignment.
- **Game tiles**: custom shape, rounded corners and custom icons.
- **Profile**: custom avatar and original PS5 presence dots (including Busy).
- **Home menu**: background video or picture, effects, PlayStation particles, clock and date, live previews in Shell Menu.

### Game Options and Game Information

- **★ Cheats** for the selected game.
- **★ Plugins** management for the selected game.
- **★ Trophy Unlock All** / **Lock All**.
- **★ Copy / Move** to Home tabs.
- **★ Hide App**: confirmation popup with the restore path in Shell Menu → Console → Hidden apps.
- **★ Delete Update** for installed titles.
- **Go to Game Hub** from Game Data Management.
- **Folder actions**: Remove from Folder from a game's Options menu; Delete Folder (with confirmation) from a folder's Options menu; all other folder management is in Shell Menu.
- **Game Information**: Title ID, Content ID, SDK version, mount path, version and additional rows on the game's Information screen.

### Game Overlay

- Frame rate, CPU, GPU, memory, temperatures, fan speed, IP address, storage and system information.
- Home Screen OSD and in-game performance bar.
- Configurable position, alignment, font size, metric order and refresh.
- `all_cpu_usage` per-core CPU mode.
- FPS precision and unit settings.
- Metric values and layout adapt to enabled items.

### Toolbox

- Native pages in system Settings and the quick menu.
- **HEN Update Manager**: checks releases from [Andrew-dll/AniketosHEN_2.0](https://github.com/Andrew-dll/AniketosHEN_2.0/releases) at boot once per version, displays installed and latest version, verifies SHA-256, Ed25519 signature and ELF header, stages updates in `/data/AniketosHEN_2.0/update/`, supports retry and boot override.
- **Payload Manager**: Installed Payloads, Autostart, Included Payloads, Browse Catalog and Catalog settings.
- **Package Installer**: package discovery and install from internal storage, `/data`, `/data/pkg`, USB drives and extended storage; plus the web queue server on port `9090`.
- **Plugins**: plugin inventory and management.
- **Cheats**: installed cheat files, online download, sync engine and visual cheats menu.
- **Trophies**: trophy tools and game trophies page.
- **Remote Play** pairing details.
- **Connect from PC and Phone** page.
- **System and hardware tools**: fan control, console info, disc, USB and external storage, network, power, debug toggles.
- **Debug Settings** page.
- **About**: credits, lineage, projects, find me and support information.

### Payload Manager

- **Installed**: every installed payload with version, Running/Stopped state, autostart position, metadata, update action and Remove.
- **Autostart**: master switch, Add payload, ordered boot list, move, per-payload delay and Remove.
- **Included Payloads**: embedded **Kstuff-NG**, autoload toggle and description.
- **Browse Catalog**: curated online catalog with icons, categories, version/status subtitles, search and details.
- **Catalog settings**: sources, cache, last refresh, custom https sources up to eight, source validation and cache pruning.
- Installs and updates over HTTPS with SHA-256 verification, ELF validation, atomic writes and progress page.
- Per-payload metadata and autostart markers.
- Conflict warnings for system/known payloads.
- Update manifest and rollback protection.

### Packages and installs

- Package discovery in `/data`, `/data/pkg`, drive roots, `pkgs` folders and Connect uploads.
- **Package queue server** on port `9090`: upload page and API, queue list, pause, resume, cancel, retry, remove, clear, install from URL and local path, delete-after-install and status polling.
- Native package installation through `sceAppInstUtilInstallByPackage`.
- Local package metadata inspection with title, Content ID, version, size, category and SFO data.
- Support for add-on content and package management.
- Package upload from Connect from PC and Phone into `/data/pkg`.
- Package download from URL with progress and cancel.
- Package removal from the console page.

### Plugins and payloads

- User payloads in `/data/AniketosHEN_2.0/payloads/` and USB drives.
- External plugins in `/data/AniketosHEN_2.0/plugins/` with `.onion_plugin` compatibility.
- Plugin folders in `/data/AniketosHEN_2.0/pluginloader/<TITLEID>/` and `pluginloader/all/` with config and status files.
- `plugins.ini` with `[DEFAULT]` and `[TITLEID]` sections and `?autoload` rules.
- `.prx`, `.sprx`, `.self` and ELF plugin support.
- Early plugin loading at the game entry point with a restart guard.
- Plugin notifications, inventory, enable/disable, remove and per-title status.
- `sprx/catalog.ini` and GoldHEN-style `plugins.ini` compatibility.
- Kstuff-NG embedded payload and `/data/AniketosHEN_2.0/kstuff.elf` runtime override.
- Autostart payload deduplication by identity, delay and executable ELF validation.

### Cheats and trophies

- Cheat engine for JSON, SHN (`.xml.shn`), MC4 and ShnExt files.
- Cheat catalog sync with configurable mirror (`auto`, `github`, `cnb`).
- Cheat download for one game or the whole collection.
- Toggle cheats from Toolbox or in-game **Visual Cheats Menu** (`L1 + L3 + R3`) in classic `pui2` or Kabuki `pui3` style.
- Trophies page: view, unlock, lock and unlock-all/lock-all actions.
- Trophies options menu entries and web trophies panel.

### Connect from PC and Phone

- Built-in HTTPS web server with address display and QR code.
- Pairing code shown on the PS5 with browser approval and paired devices list.
- **Devices** page with online state and revoke actions.
- **Files** manager for internal storage, USB and extended storage: copy, move, rename, delete, new folders, search, upload/download and shortcuts.
- **Packages** page: list, upload, URL download, install and delete.
- **Cheats** page.
- **Trophies** page.
- **Saves** page: list, upload, download, restore and delete save backups.
- **Screenshots** and media pages with remote operations.
- **Console** panel, system stats, live telemetry, game state and remote commands.
- **Discord Rich Presence** integration with companion app protocol, hidden games, show options and port `8000`. It shares port `8000` with the Shell Menu Discord RPC Server, so the two are mutually exclusive: enabling one turns the other off.
- **Photos** / Gallery support.
- **Keyboard and mouse** profile editing and AutoStart.
- **Console information** with confirmation for sensitive values.
- Photo and picture uploads from phones apply JPEG EXIF orientation once so avatars, backgrounds, game icons, particles and Files photo uploads stay upright; videos are uploaded unchanged.
- Access without approval setting, browser device expiry and PIN lock support.
- Approval prompts from the browser appear on top even while the Shell Menu is open.

### x5Guard

- **PlayStation Network Blocker** on by default: blocks PSN sign-in, sign-in prompts, Store, network update flows and related system actions.
- Top banner reporting what was blocked.
- **Built-in DNS**: local resolver using nanoDNS-compatible rules, upstream servers, overrides, exceptions, statistics and live log.
- **System UI Dumper**: saves system app bundles to `/data/AniketosHEN_2.0/dumps/rnps/<firmware>/` with index and optional sending.
- **Diagnostics**: firmware, model, feature lookup and missed lookups log.
- **Send app dumps to the team** upload flow.
- All shields switchable from the x5Guard page.

### Controllers, keyboard, mouse and audio

- **DualShock 4 in PS5 games**: wireless DS4 presented as a DualSense controller, with controller bridge, light bar, rumble, touchpad and gyro mapping.
- **Bluetooth headphones**: pair and connect headsets, speakers and earbuds; audio capture and playback path in the utility daemon; USB adapter support and Realtek uploader; per-headset settings.
- **Keyboard and mouse for games**: USB and Bluetooth keyboard/mouse mapped to controller input, per-game profiles, deadzones, curves and keyboard captures.
- **Mouse pointer for the system UI** and **glyph key / emoji** on the system keyboard.
- **Controller tools**: light bar colours and animations, player LEDs, vibration test and console sound mirrored to the DualSense speaker.
- Shared controller shortcuts for Toolbox and Cheats.

### Services

- **FTP Server** on port `2121`.
- **Kernel Log Server** on port `3232`.
- **Web Server** on port `8080`.
- **Shell Server** on port `2323`.
- **Debug Server** on port `2159`.
- **Discord RPC Server** on port `8000`. It shares port `8000` with Connect's Discord Rich Presence, so the two are mutually exclusive: enabling one turns the other off.
- Service toggles in Shell Menu → Console → Services and persisted in config.
- Embedded service binaries written to `/data/AniketosHEN_2.0/assets/`.
- **Mount USB and External Drives** for apps and games, with sandbox mount journal, unmount cleanup and sleep handling.

### System tools, security and updates

- **Remote Play pairing** and registration details with USB export.
- **Fan control**: automatic or manual temperature threshold, reset to stock.
- **Power tools**: Rest Mode, reboot, power off, close running app, restart daemon and reload ShellUI.
- **Hidden apps** and restore.
- **Input/Output**: Title IDs, keyboard capture, mouse cursor, OSK glyphs.
- **PIN lock** for Toolbox, Shell Menu and HEN button menu; five wrong attempts backoff.
- **Error reports** stored locally and optionally sent to the relay.
- **HEN Update Manager**.
- **Debug toggles**: DevKit/TestKit info overlay, expired banner and debug settings.
- **OnionHEN migration**: copies config, payloads, plugins, cheats, SPRX files, custom `kstuff.elf` and `no_kstuff` marker on first start, without modifying `/data/OnionHEN`.

### Translations and accessibility

- 14 language catalogs: `ar-SA`, `de-DE`, `en-US`, `es-ES`, `fr-FR`, `it-IT`, `ja-JP`, `ko-KR`, `pl-PL`, `pt-BR`, `ru-RU`, `th-TH`, `zh-CN` and `zh-TW`.
- Identical key sets across every locale, printf placeholder checks and consistency validation at build time.
- ShellUI uses the console's font, icons, glass focus, switches and sounds with configurable text size and custom fonts.
- RTL and localized strings for Toolbox, Shell Menu, Connect site, notifications and new backend features.

## Media and runtime paths

```text
/data/AniketosHEN_2.0/ShellUI/videos/      looping background videos (.mp4/.m4v, H.264)
/data/AniketosHEN_2.0/ShellUI/background/  still background pictures
/data/AniketosHEN_2.0/ShellUI/particles/   particle pictures
/data/AniketosHEN_2.0/ShellUI/avatars/     avatar pictures (GIF/WebP/PNG/JPG)
/data/AniketosHEN_2.0/ShellUI/icons/       game icons (<TITLEID>.gif/.webp/.png/.jpg)
/data/AniketosHEN_2.0/fonts/               custom system fonts (.otf/.ttf)
/data/AniketosHEN_2.0/payloads/            standalone ELF payloads
/data/AniketosHEN_2.0/plugins/             optional plugin ELFs
/data/AniketosHEN_2.0/pluginloader/        per-title plugin folders
/data/AniketosHEN_2.0/cheats/              cheat files
/data/AniketosHEN_2.0/pkg/                 package uploads and local packages
/data/AniketosHEN_2.0/update/              staged HEN updates
/data/AniketosHEN_2.0/reports/             scrubbed error reports
/data/AniketosHEN_2.0/dumps/               x5Guard System UI Dumper output
/data/AniketosHEN_2.0/fonts/               custom fonts
/data/AniketosHEN_2.0/config.ini           versioned configuration
/data/AniketosHEN_2.0/folders.json         PS5 Home folders
/data/AniketosHEN_2.0/game_icons.json      game icon associations
/data/AniketosHEN_2.0/home_tabs.json       Home tabs
/data/AniketosHEN_2.0/connect/             Connect QR and paired devices
```

Media can also be placed in `/mnt/usbN/AniketosHEN_2.0/videos` and the other media folders.

## Configuration

AniketosHEN reads and writes `/data/AniketosHEN_2.0/config.ini` (and `/user/data/AniketosHEN_2.0/config.ini` from ShellUI). The file is versioned (`schema_version=1`) and contains sections for `toolbox`, `reports`, `kstuff`, `payload_center`, `services`, `mounts`, `overlay`, `cooling`, `shortcuts`, `cheats`, `app_jailbreak`, `rest_mode`, `update`, `shell_menu` and the other features described above. Most settings are managed from Toolbox or Shell Menu; manual edits are preserved.

Runtime data lives under `/data/AniketosHEN_2.0/`; temporary sockets, ready markers and PID files live under `/system_tmp/onionhen/` for compatibility with existing payloads.

## Build

### Requirements

- PS5 Payload SDK (`PS5_PAYLOAD_SDK`) with firmware 14.40 and 14.42 kernel offsets (`ps5-payload-dev/sdk` commit `dfcd88c` or newer; the v0.50 release predates 14.23+ support)
- CMake 3.20+, Ninja and a C++20 clang toolchain
- Python 3 for i18n catalog generation
- `xz` for bootstrapper compression
- `rsvg-convert` or ImageMagick for SVG icon rasterization
- git for the generated build version header

### Build steps

Place the pinned embedded dependency ELFs (`kstuff.elf`, `ftpsrv.elf`, `gdbsrv.elf`, `klogsrv.elf`, `rpcsrv.elf`, `shsrv.elf` and `websrv.elf`) in `.cache/dependencies/`, then configure and build `source/` with CMake and Ninja against the PS5 Payload SDK. The build generates the i18n catalogs, compiles the libraries, daemon, util, bootstrapper, unpacker and ShellUI, and writes `build/bin/AniketosHEN.elf`.

## Something went wrong?

- Logs: critical startup and crash failures go directly to the system log (`klog`); no log files are written.
- Reports: `/data/AniketosHEN_2.0/reports/`.
- Diagnostic dump: x5Guard → Diagnostics.
- If the start crashed ShellUI, resend `AniketosHEN.elf`: the stuck start is unloaded and the system restarts once.

## Community

Join the Discord server for support, bug reports and release notifications: https://discord.gg/xFGK9vnve6

## Credits

AniketosHEN is maintained by **AlexZero** and **Andriushka.exe**. It is a fork of **OnionHEN**, itself derived from **etaHEN**. See [NOTICE.md](NOTICE.md) and [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md) for the complete authorship, third-party components, licenses and attributions.

## License

GNU General Public License v3.0 or later. See [LICENSE](LICENSE).
