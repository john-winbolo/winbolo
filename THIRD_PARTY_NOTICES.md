# Third-Party Notices

WinBolo uses the following third-party libraries, code, artwork and sounds.

WinBolo itself is licensed under the GNU General Public License, version 3 or
later (see [LICENSE](LICENSE)). Every code library below is under a licence
that can be combined with it, except the Steamworks SDK, which is covered by
[LICENSE-EXCEPTION.md](LICENSE-EXCEPTION.md).

## Bolo graphics and sounds

- Designs copyright 1987-1995 Stuart Cheshire. **Not licensed under the GPL.**
- WinBolo's versions of them, including the high-resolution redraws and
  greyscale versions, were made by John Morrison from the original Bolo
  graphics and sounds. Because they reproduce Stuart Cheshire's designs, they
  cannot be licensed without him, and the GPL does not apply to them.
- Used with the permission of Stuart Cheshire, for distribution as part of
  WinBolo. This permission does not extend to any other use. If you
  distribute WinBolo or a modified version, these files remain Stuart
  Cheshire's and are not covered by the GPL.
- WinBolo's graphics and sounds have been published with its source code since
  12 December 2008, first on Google Code and winbolo.com, and later on GitHub.
- Files:
  - `data/tile.bmp`, `data/tanks.bmp`, `data/pillbox.bmp`, `data/base.bmp`,
    `data/boats.bmp`, `data/items.bmp` and `data/skin.bmp`
  - every file in `data/svg/` (the high-resolution tiles and sprites)
  - every image in `data/skins/classic-greyscale/` (the Classic Greyscale skin)
  - the game sounds in `data/sounds/`: `big_explosion_*`, `bubbles`,
    `farming_tree_*`, `hit_tank_*`, `man_building_*`, `man_dying_*`,
    `man_lay_mine_near`, `mine_explosion_*`, `shooting_*`, `shot_building_*`,
    `shot_tree_*` and `tank_sinking_*`. The lobby and ping sounds are not
    included: the lobby sounds are listed under [Audio](#audio), and the ping
    sounds (`ping_default.wav`, `ping_caution.wav`) were added by Andrew Roth
    as part of WinBolo and are covered by the GPL.
  - Everard Island, Bolo's original built-in map: `data/maps/Everard Island.map`
    and the copy compiled into the program from
    `src/bolo/public/everard_map.h`
  - `data/maps/tutorials/Classic Tutorial.map`, the map the old built-in
    tutorial was played on and the Classic Tutorial scenario is played on
- Apart from the built-in copy of Everard Island, they are separate data files
  that WinBolo loads at run time, not part of the program's code, so they can
  be distributed alongside the GPL program under their own terms.
- A skin can replace any of the graphics and sounds; see
  [docs/SKINS.md](docs/SKINS.md). A skin can also replace the 3D view's models; see
  [docs/SKINS_3D.md](docs/SKINS_3D.md).

## Bolo community maps

- Location: `data/maps/*.map`, except Everard Island
  (above).
- Made by members of the Bolo community and shared publicly on Bolo FTP map
  archives and Usenet newsgroups. Each map remains its author's work.
  **Not licensed under the GPL.**
- Included in WinBolo as freely shared community maps, the way Bolo players
  have always passed them around. `data/maps/readme.txt` describes how the
  original selection was chosen.
- If you made one of these maps and want it credited or removed, open an
  issue.
- They are separate data files that WinBolo loads at run time, distributed
  alongside the GPL program under their own terms.
- The scenario scripts beside some maps (`*.scenario.lua`) are WinBolo's own
  code and are covered by the GPL.

## FetchContent Dependencies (downloaded at build time)

### SDL3 (Simple DirectMedia Layer)
- Version: 3.4.22
- License: Zlib
- https://github.com/libsdl-org/SDL

### SDL3_ttf
- Version: 3.2.2
- License: Zlib
- https://github.com/libsdl-org/SDL_ttf
- Pulls in FreeType (FreeType License) and HarfBuzz (MIT)

### Dear ImGui
- Version: v1.93.1-docking (the wasm client and log viewer track the docking branch)
- License: MIT
- https://github.com/ocornut/imgui

### Lua
- Version: 5.4.7
- License: MIT
- https://github.com/walterschell/Lua

### LuaJIT (default on desktop; -DWINBOLO_LUAJIT=OFF builds PUC-Lua 5.4 instead)
- Version: v2.1 branch, commit faaf663340347a78b22ed94c63c24fe090bd9784
- License: MIT
- https://github.com/LuaJIT/LuaJIT
- Author: Mike Pall
- Runs the bot brains. Not available on wasm or iOS.

### zlib (includes minizip)
- Version: 1.4
- License: Zlib
- https://github.com/madler/zlib

### Zstandard (zstd)
- Version: 1.5.7
- License: BSD 3-Clause (zstd is dual-licensed BSD 3-Clause or GPLv2; WinBolo uses it under BSD 3-Clause)
- https://github.com/facebook/zstd
- Compresses the brain recordings and the Bot Host brain packs. Built as a static library from its build/cmake folder.

### cJSON
- Version: 1.7.19
- License: MIT
- https://github.com/DaveGamble/cJSON

### libopus
- Version: 1.6.1
- License: BSD 3-Clause, with the royalty-free patent licenses listed in its COPYING
- https://github.com/xiph/opus
- The voice chat codec, in the desktop and wasm clients. The dedicated server forwards encoded frames without decoding them and does not link it.

### SpeexDSP
- Version: 1.2.1, commit ba75b509fb1c5940ea07fa2ba5552e44f3a3576b (pinned to a commit because the newest release tag ships autotools only; the CMake build lives on main)
- License: BSD 3-Clause
- https://github.com/xiph/speexdsp
- Echo cancellation, noise suppression and automatic gain control on captured voice. Desktop client only — the browser gets these from getUserMedia.

### curl (Windows only; Linux/macOS use system libcurl)
- Version: 8.23.0
- License: MIT
- https://github.com/curl/curl

### libmaxminddb (optional, for GeoIP)
- Version: 1.14.1
- License: Apache 2.0
- https://github.com/maxmind/libmaxminddb

### ONNX Runtime (optional, for ML brain inference)
- Version: 1.22.0
- License: MIT
- https://github.com/microsoft/onnxruntime
- The prebuilt library bundles over sixty components under Apache 2.0, BSD
  and MIT licences, among them protobuf, Eigen, Boost, abseil, flatbuffers and
  cpuinfo. Their notices are in ONNX Runtime's
  [ThirdPartyNotices.txt](https://github.com/microsoft/onnxruntime/blob/v1.22.0/ThirdPartyNotices.txt),
  which ships with every WinBolo build that includes the library as
  `THIRD_PARTY_NOTICES-onnxruntime.txt`, beside this file.

### libplum (optional, BOLO_PORTMAP; not built on iOS or wasm)
- Version: 0.6.0
- License: Mozilla Public License 2.0
- https://github.com/paullouisageneau/libplum
- UPnP / NAT-PMP / PCP port mapping for hosted servers

### sentry-native (optional, ENABLE_SENTRY; desktop)
- Version: 0.17.7
- License: MIT
- https://github.com/getsentry/sentry-native
- On Windows (MSVC) and Linux, sentry-native is built with its crashpad
  backend, which brings in the two libraries below. MinGW and macOS use its
  in-process backend and include neither.

#### crashpad (sentry-native's fork, bundled with sentry-native)
- License: Apache 2.0
- https://github.com/getsentry/crashpad

#### mini_chromium (bundled with crashpad)
- License: BSD 3-Clause
- https://github.com/getsentry/mini_chromium

### sentry-cocoa (optional, ENABLE_SENTRY; iOS)
- Version: 9.36.1
- License: MIT
- https://github.com/getsentry/sentry-cocoa

## Not included: Steamworks SDK

### Steamworks SDK (optional; Steam builds only)
- Owner: Valve Corporation
- License: proprietary, under the
  [Steamworks SDK Access Agreement](https://partner.steamgames.com/documentation/sdk_access_agreement).
  Not licensed under the GPL.
- Not included in this repository or in any WinBolo source release. A Steam
  build needs a copy placed in `third_party/steamworks/`, obtained from Valve;
  without it the build uses `src/steam/steam_wrapper_stub.c` instead.
- A Steam build links the SDK's `steam_api` runtime library and ships it beside
  the game. The copyright holders of WinBolo permit this linking and
  distribution in Permission 1 of [LICENSE-EXCEPTION.md](LICENSE-EXCEPTION.md).
- Provides the Steam overlay, rich presence, achievements, Steam Input and the
  Workshop.

## Vendored Source

### TweetNaCl
- Location: src/third_party/tweetnacl/
- License: Public domain
- https://tweetnacl.cr.yp.to
- Authors: Daniel J. Bernstein, Tanja Lange, Peter Schwabe
- Used for Ed25519 request signing

### nanosvg
- Location: src/third_party/nanosvg/
- License: Zlib
- https://github.com/memononen/nanosvg
- Author: Mikko Mononen
- Modified for WinBolo: nanosvg.h wraps the NSVGpaint anonymous union in
  `#pragma warning(push/disable: 4201/pop)` under `_MSC_VER`, so including
  the header does not disable C4201 in caller code. Re-apply on upgrade.

### stb_image
- Location: src/third_party/stb/
- Version: 2.30
- License: Public domain / MIT (dual-licensed)
- https://github.com/nothings/stb
- Author: Sean Barrett

### msf_gif
- Location: src/third_party/msf_gif/
- Version: 2.4
- License: MIT / Public domain (dual-licensed)
- https://github.com/notnullnotvoid/msf_gif
- Author: Miles Fogle
- Used to encode the post-game recap's highlight clips as animated GIFs

### utf8proc
- Location: src/third_party/utf8proc/
- Version: 2.10.0
- License: MIT
- https://github.com/JuliaStrings/utf8proc
- Authors: Steven G. Johnson, Jiahao Chen, Peter Colberg, Tony Kelman, Scott P. Jones, and other contributors; Public Software Group e. V.
- Used for UTF-8 NFC normalization and codepoint property lookup in player-name validation

### imgui_markdown
- Location: src/third_party/imgui_markdown/
- Commit: 7f88a689f783b5f628a2c446ccc2e7198e732dfe (2026-05-18)
- License: Zlib
- https://github.com/juliettef/imgui_markdown
- Authors: Juliette Foucaut, Doug Binks
- Used to render the in-game news popup (headings, emphasis, links, images)

### mdns
- Location: src/third_party/mdns/
- Version: 1.4.3
- License: Public domain
- https://github.com/mjansson/mdns
- Author: Mattias Jansson

### ImGuiColorTextEdit
- Location: src/third_party/ImGuiColorTextEdit/
- Commit: 264bee49ddc3c789b05d928d09c628649458da47 (2025-10-11)
- License: MIT
- https://github.com/santaclose/ImGuiColorTextEdit
- Authors: BalazsJako (original), santaclose
- The map editor's scenario script pane - a text editor with Lua syntax
  highlighting. Only TextEditor.h, TextEditor.cpp, LanguageDefinitions.cpp
  and LICENSE are taken; the demo panel and tests are not.
- Modified for WinBolo: GetLineCount casts mLines.size() to int, and
  SetPalette gives palletteBase a starting value ahead of its switch, so
  MSVC's /W4 /WX /sdl build accepts the header and the sources.
  Re-apply on upgrade.

### MD5 (RFC 1321 reference)
- Location: src/common/md5.c, src/common/md5.h
- License: Public domain
- https://www.rfc-editor.org/rfc/rfc1321
- Used for the lobby map-upload MD5 handshake (integrity check only — not cryptographically safe)

### Lua 5.4 pattern matcher
- Location: src/scenario/scenario_pattern.c
- Version: 5.4.7 (the PATTERN MATCHING section of lstrlib.c)
- License: MIT
- https://www.lua.org
- Authors: R. Ierusalimschy, L. H. de Figueiredo, W. Celes (Lua.org, PUC-Rio)
- Serves string.find, string.match, string.gmatch and string.gsub to
  scenario scripts, with 5.4's behaviour on LuaJIT hosts as well
- Modified for WinBolo: every matcher step is counted and charged to the
  scenario instruction budgets, gmatch's iterator resets its recursion depth
  on each call, and the few 5.4 API calls LuaJIT lacks are shimmed. Lua's
  notice is kept at the top of the file. Re-apply on upgrade.

### ldump
- Location: brains/GoalHunter/ldump.lua and brains/GoalHunter/opt/ldump.lua
- Version: 1.4.0 (the library's init.lua)
- License: MIT No Attribution (MIT-0)
- https://github.com/girvel/ldump
- Author: Nikita Dobrynin (girvel)
- A Lua serialisation library. The GoalHunter brain's debugger uses it to
  snapshot and restore the brain's state. The two copies are identical; the
  root one is the recorder build and `opt/` the production build.
- Unmodified apart from the origin line at the top of each copy. The licence
  asks for no credit; the entry is here so the file is not taken for WinBolo's
  own code.

### CoreMark
- Location: src/third_party/coremark/
- Commit: 1f483d5b8316753a742cbf5590caf5bd0a4e4777 (eembc/coremark)
- License: Apache 2.0, with the EEMBC Acceptable Use Agreement for the
  CoreMark name (src/third_party/coremark/LICENSE.md)
- https://github.com/eembc/coremark
- Author: EEMBC (Shay Gal-On)
- The 2 s CPU speed test (-cputest, src/cpu_speed/). Its numbers are for
  comparing machines. WinBolo calls them the CPU speed score (speed_1t,
  speed_all); they are not CoreMark scores and do not carry that name.
- The upstream files are unmodified. WinBolo's own port files are in
  src/third_party/coremark/winbolo/ in place of CoreMark's port directories;
  see src/third_party/coremark/WINBOLO_CHANGES.txt.

## Controller Glyphs

### Xelu's Free Controller & Key Prompts
- Location: data/controller/
- License: CC0 1.0 (public domain)
- https://thoseawesomeguys.com/prompts/
- Author: Nicolae (Xelu) Berbece
- Xbox, PlayStation 5, Nintendo Switch, and keyboard/mouse glyph atlases used as the Path B (non-Steam-Input) glyph fallback for on-screen button hints

## Fonts

### Inter
- Location: data/fonts/InterVariable.ttf
- License: SIL Open Font License 1.1
- https://github.com/rsms/inter
- Author: Rasmus Andersson

### Noto Sans CJK
- Location: data/fonts/NotoSansCJK{jp,kr,sc,tc}-Regular.otf
- License: SIL Open Font License 1.1 (data/fonts/LICENSE)
- https://github.com/notofonts/noto-cjk
- Author: Google LLC, Adobe Inc.

### Sarasa Mono Slab
- Location: data/fonts/SarasaMonoSlab{J,K,SC,TC}-Regular.ttf
- License: SIL Open Font License 1.1 (data/fonts/LICENSE)
- https://github.com/be5invis/Sarasa-Gothic
- Author: belleve invis (Renzhi Li)

## Audio

### Universal UI/Menu Soundpack
- Location: data/sounds/lobby_chat.wav, data/sounds/lobby_ready.wav, data/sounds/lobby_unready.wav, data/sounds/lobby_player_join.wav, data/sounds/lobby_player_leave.wav, data/sounds/lobby_countdown.wav
- License: Creative Commons Attribution 4.0 International (CC BY 4.0)
- https://cyrex-studios.itch.io/universal-ui-soundpack
- Author: Nathan Gibson
- Lobby UI and event sound effects (chat, ready/unready, player join/leave, countdown tick).

### Race start beeps
- Location: data/sounds/lobby_game_start.wav
- License: Pixabay Content License
- https://pixabay.com/sound-effects/film-special-effects-race-start-beeps-125125/
- Source: Pixabay
- Lobby game-start sound.

## Data Files

### IPinfo Lite
- IP address data powered by [IPinfo](https://ipinfo.io).
- Location: data/ipinfo_lite.mmdb in a built or released copy of WinBolo. It is not in this repository: the build downloads it from IPinfo (see [docs/BUILDING.md](docs/BUILDING.md#geoip-lookups)).
- License: Creative Commons Attribution-ShareAlike 4.0 International (CC BY-SA 4.0), https://creativecommons.org/licenses/by-sa/4.0/
- https://ipinfo.io/lite
- Author: IPinfo (https://ipinfo.io)
- Used by the server (and the in-client game browser) for IP-to-country lookups via libmaxminddb. WinBolo reads only each network's country code. The file is shipped unmodified, under its own licence; it is not covered by the GPL.

### Codicons (GitHub icon)
- Location: data/ui/github.svg, data/ui/github-outline.svg
- License: Creative Commons Attribution 4.0 International (CC BY 4.0), https://creativecommons.org/licenses/by/4.0/. The Codicons repository licenses its icons under CC BY 4.0 and only its code under MIT.
- https://github.com/microsoft/vscode-codicons
- Author: Microsoft Corporation
- github.svg is the icon as published (src/icons/github.svg), used for the repository link in the About box. github-outline.svg is a modified copy for the main menu: coordinates rounded and shifted on to a 24-unit grid, the cat stroked rather than filled, and the viewBox padded so the mark draws smaller.

### List of Dirty, Naughty, Obscene, and Otherwise Bad Words
- Location: src/third_party/ldnoobw/ (the lists as published), src/bolo/word_filter_data.inc (the table built from them, compiled into the game and the Log Viewer)
- License: Creative Commons Attribution 4.0 International (CC BY 4.0), https://creativecommons.org/licenses/by/4.0/
- https://github.com/LDNOOBW/List-of-Dirty-Naughty-Obscene-and-Otherwise-Bad-Words
- Author: Shutterstock, Inc. and contributors
- Version: commit 5faf2ba42d7b1c0977169ec3611df25a3c08eb13
- The words the Hide Offensive Words setting hides in chat and player names. The files in src/third_party/ldnoobw/ are unmodified. The table is a modified copy, built by tools/gen_word_filter.py: it holds the English list, the lists of the languages the game is translated into, and the Arabic, Persian, Hindi and Thai lists; terms are lower-cased and merged, single Chinese, Japanese and Korean characters are dropped, and the terms in tools/word_filter_remove.txt are taken out.

### flag-icons
- Location: data/flags/
- License: MIT
- https://github.com/lipis/flag-icons
- Author: Panayiotis Lipiridis and contributors
- Version: v7.5.0 (commit 7aa5b2bdddd570ece62c812c0cb588ccdc099e2e)
- The flag SVG art in data/flags/ comes from this project. data/flags/countries.csv is derived from its country.json: the English country names keyed by the 2-char flag basenames.
