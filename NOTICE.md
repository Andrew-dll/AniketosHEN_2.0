# NOTICE

AniketosHEN is a fork of **OnionHEN**
(<https://github.com/aydencharles/onionHEN>), which is itself derived from
**etaHEN** (<https://github.com/LightningMods/etaHEN>).

## Authorship

Most of the software in this repository was written before this fork, by:

- **麒麟/0xp0co** and the OnionHEN contributors — OnionHEN
  (<https://github.com/aydencharles/onionHEN>);
- **LightningMods** and the etaHEN contributors — etaHEN, the source base of
  OnionHEN;
- **John Törnblom** — elfldr and the PS5 payload SDK
  (<https://github.com/ps5-payload-dev>), on which the private loader and
  parts of the bootstrapper are built;
- **astrelsky** — libhijacker and libNidResolver;
- **buzzer-re** — NineS, from which `source/lib/nines` is derived;
- **EchoStretch**, **sleirsgoevy** and contributors — kstuff-ng
  (<https://github.com/EchoStretch/kstuff-ng>), embedded unmodified as
  `kstuff.elf`;
- **drakmor** — nanoDNS (<https://github.com/drakmor/nanoDNS>), from which
  x5Guard's built-in DNS (`source/util/source/x5guard_dns.cpp`,
  `x5guard_dns_service.cpp`) is ported;
- **ItsBlurf** — PoorDS4 (<https://github.com/ItsBlurf/PoorDS4>), from
  which DualShock 4 in PS5 games (`source/include/aniketos/ds4_bridge.hpp`,
  `source/agents/ds4_agent`, `source/daemon/services/ds4_service.cpp`,
  `source/shellui/features/aniketos_shell/controller/ds4_source.cpp`) is ported;
  PoorDS4 is developed from **StonedModder**'s Ghostcontrol
  (<https://github.com/StonedModder/Ghostcontrol-PS5-USB-Controller-Patcher>);
- **X-F1REBALL-X** — HearBridge-PS5
  (<https://github.com/X-F1REBALL-X/HearBridge-PS5>), from which the
  Bluetooth headphones engine (`source/lib/bt_audio`) is ported, with its
  contributors **ZiZc3** (MediaTek scan pause and USB pipe fix) and
  **jamesst20** (USB Bluetooth adapter path and Realtek ROM uploader, which
  follows Linux's `btrtl` driver);
- **kokke** — tiny-AES-c; **Jouni Malinen** — base64; **Vyacheslav Patkov** —
  hde64; **Ben Hoyt** — inih; **Dave Gamble** — cJSON; **Rich Geldreich** —
  miniz; **Igor Pavlov** — LZMA SDK; **Steve Reid**, **Brad Conte**,
  **Jeffrey Walton** — SHA-1/SHA-256; **Sean Barrett**, **Jeff Roberts**,
  **Jorge L. Rodriguez** — stb; **Miles Fogle** — msf_gif; the **Keystone**,
  **curl**, **OpenSSL**, **libpsl**, **zstd**, **zlib**, **BearSSL** and
  **isa-l_crypto** authors;
- **stupiditytries** — Kabuki (<https://github.com/stupiditytries/kabuki-ps5>),
  from which the ShellUI drawing kit (`source/shellui/headers/aniketos_ui/kit`,
  `source/shellui/features/aniketos_ui/kit`: painted skins, the UI3 glass focus,
  system sounds, the layout backend) and the menus drawn with it are ported;
- **ItsJokerZz** — nexHEN (<https://github.com/ItsJokerZz/nexHEN>), from
  which the package installer backend, plugin early-load and rules code,
  mount and service helpers, self-image wrapper and Home folder scripts under
  `source/daemon/` and `source/shellui/` are adapted;
- **Zhi** — ZhiThemes (<https://github.com/itsRealZhi/ZhiThemes>),
  GPL-3.0-or-later with a GPLv3 section 7(b) attribution term, from which
  the SST font-style mapping (`style_of`) in
  `source/shellui/features/aniketos_theme/custom_font.cpp` is ported:
  **ZhiThemes by Zhi - modified for AniketosHEN**;
- the Uiverse.io authors **Admin12121**, **zanina-yassine** and
  **ashif_6672**, whose switch designs the toggle styles redraw;
- **earthonion** — np-fake-signin
  (<https://git.etawen.dev/earthonion/np-fake-signin>), from which the
  offline PS5 NP sign-in data and registry logic in
  `source/shellui/source/np_signin.cpp` and the embedded templates in
  `source/shellui/headers/np_signin_data.hpp` are adapted.

Their copyright notices (`Copyright (C) … OnionHEN / LightningMods`, John
Törnblom's and those of the other third-party authors) remain in every source
file exactly as upstream published them. Every third-party component, its
license and its upstream are listed in
[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md); the *Credits* section of
[README.md](README.md) and the Toolbox *About* page carry the lineage.

AniketosHEN does not claim authorship of that work.

## License

OnionHEN is distributed under the GNU General Public License, version 3
(see [LICENSE](LICENSE); the per-file headers say "either version 3, or (at
your option) any later version"). AniketosHEN is distributed under the same
terms. Components under `third_party/` and files that carry their own notice
(for example `source/include/ini.h`, BSD-3-Clause) keep their own licenses.

## Changes made by this fork

**This is a modified version of OnionHEN.** AniketosHEN's maintainers,
AlexZero and Andriushka.exe, have modified OnionHEN (as of its commit
`b23ffe6`, 2026-09-12) since 2026-10-02; this notice was last updated on
2026-12-21. AniketosHEN 2.0 is published as a fresh working tree. As
required by section 5(a) of the GPL, the modifications are:

- The project is named AniketosHEN in user-facing text, logs,
  notifications, documentation, build output (`AniketosHEN.elf`) and
  container/service names.
- Persistent data moved from `/data/OnionHEN` to `/data/AniketosHEN_2.0`
  (and the `/user/data` view of each). A one-time, non-destructive import of
  an existing OnionHEN data directory was added
  (`source/lib/aniketos/platform/source/migrate.c`).
- The settings library reads OnionHEN's `config.ini` as a fallback and accepts
  OnionHEN's `show_onionhen_options` key as an alias of
  `show_aniketoshen_options`.
- The project's identity is defined in one place
  (`source/include/aniketos/distribution.h`).
- The bug-report address in the crash notification became a build-time setting
  instead of OnionHEN's issue tracker.
- An OnionHEN lineage line and project link were added to the Toolbox *About*
  page.

- A Shell Menu (touchpad click) and shell-appearance features were added,
  written by this fork's maintainer. The visual reference it follows (Kabuki)
  is listed in [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md). One
  crit-daemon command (restart of the system interface) and a
  `[shell_menu]` settings section were added for them.

- Features added by the fork, most of them in the ShellUI module
  (`source/shellui`) and looked up by name at run time rather than by
  firmware offset:
  - Home screen: video or picture background, particles, clock, tile shapes,
    custom game icons and avatars, configurable Home tabs, an avatar status
    dot, and a top-bar entry on firmware the byte patch has no profile for;
  - the top-bar button's menu: Toolbox, package installation from `/data`
    and external drives, payloads, cheats, the Internet connection switch,
    unloading;
  - Shell Menu: the Kabuki style, a hardware
    information page (masked console identifiers shown only after a
    confirmation), toggle-switch styles, system look options;
  - Payload Manager (catalog, installs, updates, Autostart) and the HEN
    Update Manager (GitHub release check from
    <https://github.com/Andrew-dll/AniketosHEN_2.0> with SHA-256 and Ed25519
    signature verification);
  - x5Guard: the PlayStation Network Blocker and its Diagnostics;
  - PIN lock for the Toolbox, the Shell Menu and the HEN button menu;
  - keyboard and mouse for games (`source/agents/kbm_agent`, `source/lib/aniketos/kbm`),
    a mouse pointer for the system UI, the Visual Cheats Menu, controller
    tools, game Options menu entries, error reports;
  - fixes: the firmware version is derived from the version number, selection
    in the Shell Menu no longer resets when a live reading changes.
- Settings added to `source/lib/aniketos/settings` for the above, and strings in
  all fourteen languages of `source/i18n`.
- License texts and notices for third-party components were added
  ([THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md), `third_party/licenses/`,
  `third_party/keystone/`, `source/lib/nid_resolver/LICENSE`); comment lines
  pointing to them were added to `ini.h`, `base64.c`, `aes.c` and `mc4/aes.h`.

- Automatic fitting of large animated avatars to a 256×256 GIF (192×192 or
  128×128 when the 150 KB cap requires it), cached under the avatar directory.
  Three unmodified upstream single-header libraries under `third_party/`
  implement it: `stb/stb_image.h` (public domain / MIT, Sean Barrett and
  contributors), `stb/stb_image_resize2.h` (public domain, Jeff Roberts and
  Jorge L. Rodriguez) and `msf_gif/msf_gif.h` (MIT or public domain, Miles
  Fogle).

- x5Guard's built-in DNS (Toolbox → x5Guard™ → Built-in DNS), a port of
  drakmor's nanoDNS 0.4 (GPL-3.0, commit `fc48a51`) into the util daemon:
  `source/util/source/x5guard_dns.cpp` and `x5guard_dns_service.cpp` carry its
  notice and say what was changed (stricter packet checks, a matcher that
  does not recurse, a Toolbox switch in place of a payload, a taken port
  reported and retried). No nanoDNS binary is embedded.

- Bluetooth headphones (Toolbox → System & Hardware → Bluetooth headphones),
  a port of X-F1REBALL-X's HearBridge-PS5 1.4.0 (GPL-3.0-or-later, commit
  `215abfc`) into the util daemon: every file under `source/lib/bt_audio/engine`,
  `bt` and `a2dp` carries its notice. Changed: it runs on a thread of the
  util daemon behind a Toolbox switch instead of as its own payload, with
  the HEN's log, notifications and settings; its web page and server, Home
  tile, single-instance lock, backups, per-game sound profiles and debug
  traces are left out; the capture authid is taken for the open only and put
  back; its two volumes (the headset's and the software gain) are one volume
  in the Toolbox; its files moved to `/data/AniketosHEN_2.0/bt_audio`. No HearBridge
  binary and no adapter firmware is embedded.

- DualShock 4 in PS5 games (Shell Menu → Controller), a port of ItsBlurf's
  PoorDS4 0.2.0 (GPL-3.0-or-later, commit `aa568a5`): the files named above
  carry its notice. Kept: which controller calls of the game are answered
  and how (state and queued reads, controller information, trigger
  effects), how a DualShock 4 is told from a DualSense, what a sample
  becomes for a PS5 game and how a controller that drops out is bridged
  over. Changed: the controller is read by the HEN's own code in ShellUI
  instead of a thread injected into SceRemotePlay, and reaches the game as
  datagrams on the loopback interface instead of through a supervisor that
  copies memory between processes; the game side is an agent the daemon
  injects at every game start behind a Shell Menu switch, with the HEN's
  log and notification, instead of a payload that has to be sent and sent
  again after rest mode; a handle's user is asked from `scePadGetHandle`
  instead of read from libScePad's private client table by firmware
  profile, so no firmware-specific offset or code pattern is left. Left
  out: its loader and remote-syscall code, the status and stop payloads,
  the diagnostics files, the recovery button combination and the vibration
  relay (vibration does not work upstream either). No PoorDS4 binary is
  embedded.

- The Kabuki-style menus (Shell Menu and the cheats menu), a port of
  stupiditytries' Kabuki (GPL-3.0-or-later): every file under
  `source/shellui/headers/aniketos_ui/kit` and
  `source/shellui/features/aniketos_ui/kit`, and
  `source/shellui/features/aniketos_shell/shell_menu/sweety_layout.hpp`,
  `sweety_panel.inc` and `source/shellui/features/aniketos_shell/games/cheats_layout.inc`
  carry its notice. Kept: the painted skins, the console's UI3 glass focus
  through anchors in system mode, the system sounds played by name, and the
  idea of one layout drawn over a backend. Changed: the backend is our own
  `PuiBackend` on the HEN's ShellUI module; the Shell Menu closes if the kit
  cannot draw, while the in-game cheats menu can still use the classic PUI
  list or the system card. Left out: its payload, loader, daemon and broker.
  No Kabuki binary is embedded.

- **Changes made to nexHEN code.** The package installer backend
  (`source/daemon/packages`, `source/daemon/include/aniketos_backend`),
  mount and service helpers, early plugin loading and rules
  (`source/daemon/plugins`), self-image wrapper, clock-sync and disc-player
  helpers (`source/shellui/features/aniketos_shell/system_ui`) and Home
  folder scripts (`source/shellui/folders`) are adapted from ItsJokerZz's
  nexHEN (GPL-3.0-or-later, commit as published on
  <https://github.com/ItsJokerZz/nexHEN>), modified for AniketosHEN's
  backend, settings, logging and `/data/AniketosHEN_2.0` layout.

- **Changes made to ZhiThemes.** The SST font style mapping (`style_of`) in
  `source/shellui/features/aniketos_theme/custom_font.cpp` is ported from
  Zhi's ZhiThemes (GPL-3.0-or-later, upstream
  <https://github.com/itsRealZhi/ZhiThemes>, commit `d62582d`, 2026-11-12),
  modified for AniketosHEN in 2026-11. The file carries Zhi's copyright notice
  and the line `ZhiThemes by Zhi - modified for AniketosHEN`. No ZhiThemes
  binary, image, font, ready-made theme, script or editor is shipped. The
  Themes files, editor and related Connect pages are not part of this
  repository.

The kernel-side helpers, the cheat engine, the plugin runtime and the loaders
are as OnionHEN has them. Every OnionHEN name that was deliberately kept is
handled by the one-time migration code and compatibility aliases described
above.

## Embedded third-party binaries

- **kstuff-ng** (v1.05) - <https://github.com/EchoStretch/kstuff-ng>
  - License: GPL-3.0
  - The unmodified `kstuff.elf` release binary is placed in
    `.cache/dependencies/kstuff.elf` and embedded in the bootstrapper.

## Not affiliated

AniketosHEN is not endorsed by, or affiliated with, the OnionHEN or etaHEN
projects or Sony Interactive Entertainment.

## Maintainer

AniketosHEN is made and maintained by AlexZero and Andriushka.exe. The
welcome notification's "made by" line names both, and the Toolbox *About →
Find me on* page links AlexZero's channels; they are not a claim of authorship over the OnionHEN and etaHEN code,
whose authors are credited under *About → Credits → Lineage*, in the README
and above. OnionHEN's donation page, donor list, contributor list, tester
list and donation links were **removed** from the Toolbox and the README
because they describe OnionHEN, not this fork; they are in OnionHEN's own
repository. The images those pages used were removed as well.

## Payload Center catalog

The default Payload Center catalog is
<https://itsplk.github.io/ps5-payloads-mirror/payloads_v2.json> with icons from
`icons.json`. It lists upstream payload releases; the catalog and the payload
binaries it lists remain the work of their respective authors and are not part
of this repository (except where a project is also embedded as a payload). This
project only reads the catalog and downloads the payloads the user selects.

The Payload Center client code added by this fork is distributed under the same
GNU GPL v3-or-later terms as the rest of AniketosHEN. The remote payloads are
covered by their own licenses; check each payload's project page before
redistributing it.

