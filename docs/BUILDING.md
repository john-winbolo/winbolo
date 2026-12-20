# Building WinBolo

WinBolo uses CMake and fetches most dependencies automatically via `FetchContent`. A few platform-specific libraries must be installed beforehand.

## Dependencies fetched automatically

These are downloaded and built by CMake — no manual installation needed:

- SDL3
- SDL3_ttf (with vendored FreeType/HarfBuzz)
- Dear ImGui (docking branch)
- LuaJIT, built with its own build system (`make`, or `msvcbuild.bat` on
  Windows) — used for bot brains on Windows, Linux, macOS, Android and iOS.
  Android and iOS cross-compile it with that `make` from the NDK's and the
  SDK's clang (`cmake/bolo_luajit.cmake`); iOS builds the interpreter
  without the compiler, which the OS does not allow
- Lua 5.4 — used instead of LuaJIT on WebAssembly, where LuaJIT has no
  backend, and when `-DWINBOLO_LUAJIT=OFF` is passed
- zlib
- zstd (static library only; compresses brain-debug recordings and the
  brain files and recordings that pass between a server and a Bot Host)
- cJSON
- Opus and SpeexDSP (voice chat)
- libplum (UPnP / NAT-PMP port mapping)
- libmaxminddb (geo-IP lookups)
- Sentry Native (crash reporting)
- libcurl (Windows only — built from source with Schannel SSL)
- ONNX Runtime (optional, for ML brain inference)

## Windows

### Requirements

- Visual Studio 2019 or later (with C/C++ workload), or MinGW
- CMake 3.28+
- Git

No additional libraries are needed. All dependencies including libcurl (using Windows Schannel for SSL) are built from source.

### Build

```bash
cmake -B build -S .
cmake --build build --config Release
```

Or open the project directly in CLion / Visual Studio with CMake support.

### Output

Executables and DLLs are placed in the `build/` directory:
- `WinBolo.exe` — game client
- `WinBoloDS.exe` — dedicated server
- `LogViewer.exe` — log file viewer
- `MapEditor.exe` — map and scenario editor
- `WinBoloHeadless.exe` — headless client that runs a Lua brain

See [Build targets](#build-targets) for the full list.

## Linux

### Requirements

- GCC or Clang with C99 and C++17 support
- CMake 3.28+
- Git
- System packages:

**Debian / Ubuntu:**
```bash
sudo apt install build-essential cmake git pkg-config libcurl4-openssl-dev
```

**Fedora / RHEL:**
```bash
sudo dnf install gcc gcc-c++ make cmake git pkgconfig libcurl-devel
```

**Arch Linux:**
```bash
sudo pacman -S base-devel cmake git curl
```

libcurl is the only library WinBolo itself takes from the system on Linux.
SDL3 is fetched and built by CMake, but it needs the development headers for
the display, audio and input systems it talks to. SDL3 leaves out support for
any system whose headers are missing, so a build without them can succeed and
then have no sound or no Wayland window. On Debian / Ubuntu:

```bash
sudo apt install libx11-dev libxext-dev libxrandr-dev libxi-dev \
    libxcursor-dev libxss-dev libwayland-dev libxkbcommon-dev \
    libasound2-dev libpulse-dev libdbus-1-dev libudev-dev
```

`make` (from `build-essential`, `base-devel` or the Fedora `make` package) is
also needed to build LuaJIT.

### Build

```bash
cmake -B build -S .
cmake --build build -j$(nproc)
```

### Output

Executables are placed in the `build/` directory:
- `WinBolo` — game client
- `WinBoloDS` — dedicated server
- `LogViewer` — log file viewer
- `MapEditor` — map and scenario editor
- `WinBoloHeadless` — headless client (no window or sound) that runs a Lua brain
- `libwinbolo_gym.so` — ML training gym library
- `BrainTest` — brain debug viewer

### Build and run baseline tests

The baseline tests run `WinBoloHeadless` and `WinBoloDS`, so both must be
built. To rebuild and run the `baseline` ctest suite in one command, running
the tests only if the build succeeds:

```bash
if cmake --build ~/linux-build -j$(nproc); then ctest --test-dir ~/linux-build -R baseline -j$(nproc); else echo "build failed"; fi
```

A build failure prints `build failed` and skips the tests, rather than running ctest against old binaries. A test failure reports through ctest as normal. `-j$(nproc)` runs scenarios in parallel. `--fast` scenarios share no state. UDP scenarios start their `WinBoloDS` with `-port 0` and read the port the operating system chose back from the server's output, so they use no fixed ports, hold no CTest `RESOURCE_LOCK`, and all run at the same time.

#### Adding a new baseline scenario

Each scenario is registered in **two places**, which must stay in sync:

1. **`tests/baseline/run.sh`** — add a branch to the `dispatch_scenario` case statement mapping the scenario name to the helper invocation (`run`, `run_changes`, `run_ds`, `run_events_fast`, `run_events_udp`, `run_events_cmd_fast`, `run_scenario_fast`, `run_scenario_swap_udp`, `run_events_cmd_udp`, `run_events_cmd_udp_server_only`, `run_events_cmd_udp_two_clients`, `run_events_cmd_udp_two_clients_lobby`, `run_events_cmd_udp_three_clients`, `run_events_udp_two_clients_ticklimit`, or `run_captures_udp_two_clients`) with its arguments (map, brain, command file, etc.). Also add the name to the appropriate `for` loop in the manual-mode block at the bottom so `run.sh` with no `--scenario` flag still runs it.
2. **`CMakeLists.txt`** — add the scenario name to one of the two lists after the `warmup.*` tests:
   - `_baseline_fast` for `--fast` scenarios, which run in a single process with no network.
   - `_baseline_udp` for scenarios that start a `WinBoloDS` and connect clients to it over UDP.

   Every entry gets a 60 second timeout. A scenario that needs longer sets its own `TIMEOUT` with `set_tests_properties` after the lists, as `wave_swap_udp` does.

Why two places: `run.sh` owns the per-scenario helper args (which CMake doesn't need to know), and `CMakeLists.txt` owns the CTest properties — timeout and the `warm_binaries` fixture — that `run.sh` can't express. A shared manifest would only deduplicate the name list, at the cost of a parser on both sides, so the names are kept as a small intentional duplication.

After adding a scenario, run it once standalone to capture the golden output under `tests/baseline/expected/`. The exact form depends on the helper:

```bash
# --fast scenarios capture to expected/<name>.json or expected/<name>.jsonl
~/linux-build/WinBoloHeadless --fast --map "tests/baseline/maps/<map>" \
    --brain tests/brains/<brain>.lua --ticks 500 --seed 42 \
    --log-state tests/baseline/expected/<name>.json --quiet

# run_changes scenarios capture the change-only log instead. --log-changes
# writes one JSON line per game tick whose state differs from the last line
# written, plus tick 0 and the final tick, so a run in which the tank parks
# stays small however long it is. --record FILE also writes the run to a
# .wbv replay, and --log-terrain adds a field naming every map square whose
# terrain moved since the last line, which is the only way a run that drives
# the builder shows what the man actually did; all three flags are --fast
# only, and a run without --log-terrain carries no terrain field at all.
~/linux-build/WinBoloHeadless --fast --map "tests/baseline/maps/<map>" \
    --brain tests/brains/<brain>.lua --gametype open --ticks 720 --seed 42 \
    --log-changes tests/baseline/expected/<name>.jsonl --quiet
```

Run the capture twice and diff the two outputs before keeping one; every golden is compared byte for byte. Re-run `cmake -B ~/linux-build` to pick up the new CTest entry, then `ctest -R baseline.<name>` to verify.

The purpose-built maps under `tests/baseline/maps/` come from `tests/generate_baseline_maps.py` (one function per map); run it after changing a map and re-capture the goldens that use it.

#### Recorded-run replay fixtures

A `run_changes` scenario whose record flag is set also leaves `tests/baseline/actual/<name>.wbv`. The committed copies under `tests/fixtures/wbv/` are decoded by the `wbv_fixture_summaries` unit test through the production log-viewer reader and summarised (map name, tick count, every pill, base, start and in-use tank slot, and a hash of the terrain); the summary must match the committed `<name>.summary` beside the fixture. To refresh one, copy the new `.wbv` over the fixture and regenerate the summaries:

```bash
WB_WBV_FIXTURE_DIR=tests/fixtures/wbv ~/linux-build/WinBoloUnitTests --test wbv_summary_capture
```

`wbv_summary_capture` rewrites committed files, so it is dispatchable by name only and is not registered with CTest.

## macOS

### Requirements

- Xcode command line tools (or full Xcode)
- CMake 3.28+
- Git
- libcurl (included with macOS, but headers may need Xcode CLT)

```bash
xcode-select --install
brew install cmake
```

No other dependencies are needed — macOS ships with libcurl.

### Build

```bash
cmake -B build -S .
cmake --build build -j$(sysctl -n hw.ncpu)
```

By default, the macOS build is **universal2** (`arm64;x86_64`) so the resulting `.app` runs natively on both Apple Silicon and Intel Macs. Build time and binary size are roughly double a single-arch build. To produce a single-arch build (faster, smaller), override on the command line:

```bash
# Apple Silicon only
cmake -B build -S . -DCMAKE_OSX_ARCHITECTURES=arm64

# Intel only
cmake -B build -S . -DCMAKE_OSX_ARCHITECTURES=x86_64
```

`CMAKE_OSX_ARCHITECTURES` is sticky in the build directory's CMake cache once configured — re-running `cmake -B build -S .` without an override keeps whatever was set the first time. To switch a single-arch build dir back to universal2, either wipe it (`rm -rf build && cmake -B build -S .`) or pass `-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"` explicitly on the next configure. FetchContent dependencies built from source (SDL3, SDL3_ttf, crashpad) inherit whatever the cache holds.

Verify a finished build is universal with `lipo`:

```bash
lipo -info build/WinBolo.app/Contents/MacOS/WinBolo
# Architectures in the fat file: ... are: x86_64 arm64
```

The minimum macOS deployment target is 11.0 (Big Sur).

## iOS

### Requirements

- macOS with Xcode 14+
- CMake 3.28+

### Build

Generate an Xcode project and build from there:

```bash
cmake -B build-ios -S . -G Xcode \
    -DCMAKE_SYSTEM_NAME=iOS \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0
```

Then open `build-ios/winbolo.xcodeproj` in Xcode, select the `WinBoloIOS` target, and build.

Note: The iOS build does not use libcurl (network features use platform stubs).

### Supporter purchases

The Supporter item is a non-consumable in-app purchase, handled with
StoreKit 2 in `src/gui/ios/ios_store.swift` (built as the
`winbolo_store_apple` static library) and reached from C through
`src/store/store_apple.c`. Its product identifier is the
`supporterProductID` constant in `ios_store.swift`,
`com.winbolo.ios.supporter`, which must match the product created for the
app in App Store Connect.

To try a purchase without App Store Connect, create a StoreKit
configuration file in Xcode (File > New > File > StoreKit Configuration
File), add a non-consumable with that identifier, and choose the file under
Product > Scheme > Edit Scheme > Run > Options > StoreKit Configuration.
Transactions made that way are signed with a local Xcode certificate, not
by the App Store, so a claim built from one is not a real App Store proof.

When the player is signed in to WinBolo.net, a purchase or restore is
attached to the account: the client posts the verified transaction's signed
JWS to `POST /api/v1/supporter/claim`. Signed out, Supporter status comes
from the purchase on the device.

## Android

### Requirements

- Android SDK with platform 36 (`platforms;android-36`) and `platform-tools`
- Android NDK 27.0.12077973 (`ndk;27.0.12077973`, the version
  `android/app/build.gradle.kts` pins)
- CMake 3.31 or newer from the SDK Manager (`cmake;3.31.6`; the SDK's 3.22.1
  is too old)
- JDK 17 or newer
- A POSIX host: macOS, Linux or WSL. The native build cross-compiles LuaJIT
  with LuaJIT's own Makefile, so on a native Windows host the configure stops
  with an error
- A host `make` and a host C compiler (`cc`) on the `PATH`, which
  `cmake/bolo_luajit.cmake` and `android/app/CMakeLists.txt` look for to build
  LuaJIT and its build tools

Android Studio installs all of these except the last two. The Gradle project
is in `android/`; its native build is `android/app/CMakeLists.txt`, which
builds the same sources as the desktop and iOS clients. The APK carries `arm64-v8a` and `x86_64`, runs on
Android 8.0 (API 26) and later, and targets Android 16 (API 36).

The version comes from `cmake/bolo_version.cmake`: `versionName` is
`WINBOLO_VERSION` with `WINBOLO_VERSION_SUFFIX` appended, and `versionCode` is
the number of commits on `HEAD` (1 without git), which Play needs to rise with
every upload of the same version. Gradle reads both on every run. The About
box's commit hash and build date come from the native build's CMake configure
instead, which Gradle repeats only when a CMake input changes; delete
`android/app/.cxx` before a build to upload so they match the commit.

### Build

```bash
cd android
./gradlew assembleDebug      # both ABIs: app/build/outputs/apk/debug/app-debug.apk
./gradlew assembleRelease    # unsigned; see below for the crash-reporting DSN
```

Or open `android/` in Android Studio. See [Android](#android-1) under release
builds for the crash-reporting DSN.

#### From WSL

The build runs from a WSL shell against a Linux SDK. Install the packages with
`sdkmanager` and point the untracked `android/local.properties` at the SDK:

```bash
sdkmanager "platforms;android-36" "platform-tools" "ndk;27.0.12077973" "cmake;3.31.6"
echo "sdk.dir=$HOME/Android/Sdk" > android/local.properties
```

Gradle fetches `build-tools` for the Android Gradle plugin itself. A build for
one ABI, for a quick emulator install, is
`./gradlew assembleDebug -Pandroid.injected.build.abi=x86_64`; it writes a
test-only APK under `android/app/build/intermediates/apk/debug/`, installed
with `adb install -r -t`.

### Emulator

An AVD from Android Studio's Device Manager (Android 16, x86_64; a Google Play
image has apps for the share sheet to offer) runs the `x86_64` half of the APK.
When the emulator is in the Windows SDK and the build is in WSL, run the
Windows binaries from the WSL shell:

```bash
pgrep -a adb   # end any Linux adb server first, or adb.exe cannot see the emulator
SDK=/mnt/c/Users/<you>/AppData/Local/Android/Sdk
$SDK/emulator/emulator.exe -avd <name> -no-snapshot-load &
adb="$SDK/platform-tools/adb.exe -s emulator-5554"
$adb wait-for-device
$adb install -r android/app/build/outputs/apk/debug/app-debug.apk
$adb shell am start -n com.winbolo.android/.WinBoloActivity
$adb logcat -d
```

What matters when driving it from a shell:

- `-no-snapshot-load`: a restored snapshot has left adbd wedged.
- `-s emulator-5554` on every adb call; a second device may be attached.
- adb.exe cannot write to a Linux path: `adb.exe exec-out screencap -p > shot.png`.
- ImGui buttons do not react to `adb shell input tap`; press one with
  `adb shell input swipe x y x y 120`.
- The two-ABI debug APK is about 170 MB. Once the AVD's internal storage is
  down to Android's low-storage threshold the install fails with
  `INSTALL_FAILED_INSUFFICIENT_STORAGE`: enlarge the AVD's internal storage in
  Device Manager, or uninstall the previous build and
  `adb shell pm trim-caches 4G` first.
- A debug build logs every category at INFO to logcat; release keeps SDL's
  default, which hides them.
- The emulator's NAT passes no multicast, so LAN search and advertising cannot
  be seen there, and `10.0.2.2` reaches a server in WSL2 over TCP only; a
  WinBoloDS in WSL is joined by the WSL interface's address.

### Supporter purchases

The Supporter item is a one-time product that is bought once and kept
(acknowledged, never consumed), handled with the Play Billing Library in
`android/app/src/main/java/com/winbolo/android/WinBoloBilling.java` and
reached from C through `src/store/store_google.c`. Its product identifier
is the `SUPPORTER_PRODUCT_ID` constant in `WinBoloBilling.java`,
`supporter`, which must match the one-time product created for the app in
Play Console.

Play answers billing calls only for a build it knows: one with the
package name `com.winbolo.android`, signed with the upload key, whose
version has been uploaded to a Play Console testing track (internal
testing is enough), with the product active. A purchase is tried from a
Google account that is on the track's tester list, and listing the same
account under Play Console's licence testers gives it test payment methods
that charge nothing. Any other build runs, but shows no price and no way
to buy.

When the player is signed in to WinBolo.net, a purchase is attached to the
account: the client posts the purchase token to
`POST /api/v1/supporter/claim`. Signed out, Supporter status comes from
the purchase on the device.

### WinBolo.net signing key

`src/winbolonet/wbn_signing_key.h` in the repository is a placeholder. Reads
work, and every signed write (sign-in, a hosted game's `server/register`, the
round-log upload) is answered 401 until the real key is in the checkout. This
is the same on every platform.

## WebAssembly (WASM)

There are two WASM builds: the game client and the log viewer. Each has its own standalone CMakeLists.txt.

### Requirements

- Emscripten SDK
- Python 3 + `fonttools` — for CJK font subsetting (see below). Optional but
  strongly recommended; without it the data file is ~3× larger.
- `brotli` — only for the `wasm-dist` precompression target.

```bash
git clone https://github.com/emscripten-core/emsdk.git
cd emsdk
./emsdk install latest
./emsdk activate latest
source ./emsdk_env.sh
```

```bash
# Debian / Ubuntu: font subsetting + dist precompression tools
sudo apt install fonttools brotli
```

The Debian package is `fonttools` (lowercase); it provides the `fontTools`
module to the system `python3`, which is what the build invokes. The Python
`brotli` module is **not** needed — the subset fonts stay as `.otf`/`.ttf`, and
the `brotli` apt package above supplies the CLI used by `wasm-dist`.

The game client's 3D view draws through WebGPU with Emscripten's
`emdawnwebgpu` port (`webgpu.h` and its JS library). The SDK fetches the port
into its cache the first time a build uses it, so the first build needs
network access.

The 3D view's shaders are committed in the forms the web build compiles
(`scene3d_shaders_wgsl.inc`, `scene3d_shaders_gles.inc`), so building needs no
shader tools. Regenerating them after changing a shader needs `glslc`, `naga`
and `spirv-cross`; see [TOOLS.md](TOOLS.md#toolsbuild_scene3d_shaderspy).

### CJK font subsetting

The bundled Noto Sans CJK and Sarasa Mono Slab fonts are ~163 MB uncompressed
and dominate the preloaded `.data` file. At configure time both WASM builds
subset them to the glyph ranges WinBolo can actually display — parsed straight
out of the FetchContent'd `imgui_draw.cpp`, so they track the ImGui version —
via `cmake/subset_cjk_fonts.py`. This cuts the fonts to ~18 MB (`.data` ~212 MB
→ ~68 MB; brotli download ~62 MB → ~20 MB).

- **Noto** (ImGui dialog font) is range-pinned, so its subset is lossless.
- **Sarasa** (in-game text) is narrowed to the union of the JP/SC/KR ranges. A
  rare ideograph in a player name will tofu in-game, but it already does so in
  the lobby dialogs, so coverage is merely made consistent.

If Python 3 + `fonttools` are missing, CMake prints a warning and preloads the
full fonts — the build still succeeds, just larger. The subset re-runs only
when a source font, the script, or `imgui_draw.cpp` changes.

### Build (game client)

```bash
emcmake cmake -B build-wasm-game -S src/wasm -DCMAKE_BUILD_TYPE=Release
cmake --build build-wasm-game -j$(nproc)
```

`-DWINBOLO_WEB_GPU_TESTS=ON` adds the WebGPU test and developer modes: the
test triangle and scenes, Scene3dShot, the shader test (which puts the 3D
view's GLSL ES text, about 2.6 MB, in `winbolo.wasm`) and the page parameters
that start them (`?gpu0`, `?gpu1`, `?gpu3d`, `?shadertest`; see
[web-hosting.md](web-hosting.md#developer-page-parameters)). It also copies
`webshader.html` and its scripts into the build directory. It is off by
default, and a build for the site leaves it off; the player's 3D view is in
the build either way.

### Build (log viewer)

```bash
emcmake cmake -B build-wasm-logviewer -S src/logviewer/wasm -DCMAKE_BUILD_TYPE=Release
cmake --build build-wasm-logviewer -j$(nproc)
```

The web log viewer builds from the same sources as the desktop `LogViewer`,
with these left out:

- the WinBolo.net comments window and log browser — logs open by uploading a
  file
- the game view used for trailer capture
- the Start-button menu for tablets and the Steam Deck
- the round summary added to the events list when a log is loaded

### Testing locally

The game uses threads, which the browser allows only on a page served with the
`Cross-Origin-Opener-Policy` and `Cross-Origin-Embedder-Policy` headers, so
serve it with `serve_isolated.py`, which sends both:

```bash
python3 src/wasm/serve_isolated.py build-wasm-game 8080
# Open http://localhost:8080/winbolo.html
```

The log viewer does not use threads, so any static server works:

```bash
python3 -m http.server -d build-wasm-logviewer 8080
# Open http://localhost:8080/logviewer.html
```

To open a log as the page loads, copy it into the build directory and open
`http://localhost:8080/logviewer.html?url=<file>.wbv`. The WinBolo.net key
addresses (`/gamelog/<key>`, `?key=<key>`) need the `/logdownload` proxy, which
a plain static server does not have (see `docs/web-hosting.md`).

### Packaging for deployment

Both builds have a `wasm-dist` target that brotli- and gzip-precompresses the
web assets (for a static server with `precompressed br gzip`) and packs them,
with the licence files, into a zip in the build directory: `wasm-dist.zip` for
the game, `wasm-logviewer-dist.zip` for the log viewer. It is not part of the
normal build — run it explicitly:

```bash
cmake --build build-wasm-game --target wasm-dist
cmake --build build-wasm-logviewer --target wasm-dist
```

Requires the `brotli` CLI (see Requirements). Everyday builds skip it, so they
don't re-compress the data file.

Note: The WASM builds do not use libcurl (network features use platform stubs).

## Build targets

| Target | Description | Platforms |
|--------|-------------|-----------|
| `WinBolo` | Game client with GUI | Windows, Linux, macOS |
| `WinBoloDS` | Dedicated server | Windows, Linux, macOS |
| `LogViewer` | Log file viewer | Windows, Linux, macOS |
| `MapEditor` | Map and scenario editor | Windows, Linux, macOS |
| `WinBoloHeadless` | Headless client (no window or sound) that runs a Lua brain | Windows, Linux, macOS |
| `WinBoloBotHost` | Bot Host: runs a server's bots on another computer. `WinBolo` and `WinBoloDS` also start it as a child process, so each of them builds it and looks for it next to its own program (see [BOT_HOSTS.md](BOT_HOSTS.md)) | Windows, Linux, macOS |
| `winbolo_gym` | ML training gym (shared lib) | Windows, Linux, macOS |
| `BrainTest` | Brain debug viewer | Windows, Linux, macOS |
| `WinBoloUnitTests` | Unit tests (run through ctest; needs `WinBoloHeadless` and `WinBoloDS` built too) | Windows, Linux, macOS |
| `WinBoloIOS` | iOS app bundle | iOS |
| `dist` | Distribution zip | All desktop |
| `sign_macos` | Sign + notarize + staple app bundles and the WinBoloDS binary | macOS |
| `package_macos` | Bundle signed apps + WinBoloDS into a notarized DMG | macOS |

## Optional features

### LuaJIT (bot brains)

On by default on Windows, Linux, macOS, Android and iOS. To run the brains on
Lua 5.4 instead:

```bash
cmake -B build -S . -DWINBOLO_LUAJIT=OFF
```

The two are not guaranteed to give identical bot behaviour: LuaJIT and Lua 5.4
differ in how they handle numbers and in the order `pairs()` visits a table.
iOS runs LuaJIT's interpreter with the JIT compiler left out
(`LUAJIT_DISABLE_JIT`), since iOS does not let an app run code it wrote at run
time. An iOS build directory configured before iOS used LuaJIT keeps
`WINBOLO_LUAJIT` cached as `OFF`; reconfigure it with `-DWINBOLO_LUAJIT=ON`
or configure a new build directory. WebAssembly always uses Lua 5.4. The Android build has no switch; it
always builds LuaJIT.

### Debug switches

`WINBOLO_DEBUG_SWITCHES` decides whether the desktop programs read the
environment variables kept for debugging and automated runs: the
`WINBOLO_DEBUG_*` family (except `WINBOLO_DEBUG_SKIN3D`, which skin authors use
and every build reads), `WINBOLO_EDITOR_SCRIPT` and `WINBOLO_FRAME_DUMP`. A
build that does not read them leaves the names out of the programs altogether.

| Value | Effect |
|-------|--------|
| empty (the default) | Read in `Debug` and `RelWithDebInfo` builds, not in `Release` or `MinSizeRel`. With a multi-config generator (Visual Studio, Xcode) it is decided for each configuration. |
| `ON` | Read in every configuration. |
| `OFF` | Read in none. Use it for every build given to players, `RelWithDebInfo` ones above all (see [Release builds and debug symbols](#release-builds-and-debug-symbols)). |

```bash
cmake -B build -S . -DWINBOLO_DEBUG_SWITCHES=OFF
```

The value is cached, so a build directory keeps it until it is set again;
`-UWINBOLO_DEBUG_SWITCHES` goes back to the default. The iOS, Android and
WebAssembly builds never read the switches.

### Port mapping (UPnP / NAT-PMP)

On by default. A hosted game asks the router to forward its port. To leave it
out:

```bash
cmake -B build -S . -DBOLO_PORTMAP=OFF
```

### ONNX Runtime (ML brain inference)

Enabled by default. ONNX Runtime binaries are downloaded automatically. To disable:

```bash
cmake -B build -S . -DENABLE_ONNXRUNTIME=OFF
```

### OpenMP (parallel gym stepping)

The `winbolo_gym` library uses OpenMP to step multiple game instances in parallel. GCC includes OpenMP support (`libgomp`) by default — no extra packages needed. If using Clang, install the OpenMP runtime:

```bash
# Debian/Ubuntu (Clang only)
sudo apt install libomp-dev
```

OpenMP is detected automatically by CMake. If not found, the gym library still builds but `winbolo_step_batch()` will run sequentially.

### GeoIP lookups

The server, and the game browser for LAN games, look up each player's country in the **IPinfo Lite** database (`ipinfo_lite.mmdb`) through libmaxminddb (built automatically). The database is not in the repository. CMake downloads it at configure time, which needs a free IPinfo token in the `IPINFO_TOKEN` environment variable:

```bash
IPINFO_TOKEN=<your token> cmake -S . -B build
```

The token is used only for the download: it is not saved in `CMakeCache.txt` or the generated build files, and the download URL is never printed.

The file goes into a per-user cache shared by every build tree and worktree: `~/.cache/winbolo/` (or `$XDG_CACHE_HOME/winbolo/`) on Linux and macOS, `%LOCALAPPDATA%\winbolo\` on Windows. CMake downloads it again only when the cached copy is 30 days old, and every build of WinBolo or WinBoloDS copies it into `data/` beside them, so a database downloaded after the programs were built is picked up by the next build. These cache variables change that:

| Variable | Default | Meaning |
|---|---|---|
| `WINBOLO_GEOIP_CACHE_DIR` | as above | Where the cached copy lives |
| `WINBOLO_GEOIP_MAX_AGE_DAYS` | `30` | Download again once the copy is this many days old |
| `WINBOLO_GEOIP_REFRESH` | `OFF` | `ON` downloads on the next configure whatever the copy's age, then resets to `OFF` |

Without a token or a cached copy the build still works: CMake prints a warning, and every player's country shows as unknown, with no flag. The `dist` target is the exception: it fails rather than package a release without the database, and warns when the database it packages is `WINBOLO_GEOIP_MAX_AGE_DAYS` old or older.

The database is licensed CC BY-SA 4.0; attribution lives in `THIRD_PARTY_NOTICES.md`.

### Steam integration

The Steamworks SDK is **not in the repository** — `third_party/steamworks/` is
gitignored. Without it CMake configures a stub build: it prints

```
Steamworks SDK not found — Steam integration disabled (stubs)
```

does not define `HAVE_STEAM`, and links `src/steam/steam_wrapper_stub.c`
instead of the real wrapper. Everything builds and runs; the Steam-only
features (rich presence, Steam Input, Workshop) simply report themselves as
unavailable at runtime.

For a Steam build, get the SDK from Valve through a Steamworks partner account
and copy it into `third_party/steamworks/` before configuring. The SDK is
Valve's and is not licensed under the GPL: do not commit it, and follow Valve's
terms for it. A build that links it is distributed under Permission 1 in
[LICENSE-EXCEPTION.md](../LICENSE-EXCEPTION.md); the stub build needs no such
permission.

Copy the SDK rather than symlinking it: the ignore pattern has a trailing
slash and only matches a real directory, so a symlink could be committed. A fresh worktree or clone will not have
it, so a Steam build there needs the copy repeating.

### Sentry crash reporting

Enabled by default. Pass a DSN to activate crash reporting:

```bash
cmake -B build -S . -DSENTRY_DSN="https://key@o0.ingest.sentry.io/0"
```

To disable entirely:

```bash
cmake -B build -S . -DENABLE_SENTRY=OFF
```

Users can also disable crash reporting at runtime with the `-nocrashreporting` flag.

### Bot Hosts

The game client, `WinBoloHeadless` and `WinBoloBotHost` can run a server's
bots (see [BOT_HOSTS.md](BOT_HOSTS.md)). Four options set what a build
allows and shows. The web, Android and iOS clients have no Bot Host of
their own, and these options are not passed to their builds: their lobby
always draws the server's Bot Hosts list.

| Option | Default | What it does |
|---|---|---|
| `WINBOLO_BOTHOST_OFFICIAL_ONLY` | `ON` | `ON`: the Bot Host inside a client never takes brain code from a server. It runs only the brains installed with the game (the rule for a brain that differs from the server's is in [BOT_HOSTS.md](BOT_HOSTS.md#official-brains-only)), and only with the init values on the allowed list. `OFF`: a server may send its own brain code, and the player is asked on each join before any of it runs. The `WinBoloBotHost` program is not changed by this option. |
| `WINBOLO_BOTHOST_ALLOW_FULL_MAP` | `ON` | `ON`: a Bot Host tells the server that it takes bots that see the whole map, and a player's built-in host runs them. The player's computer then receives the whole map for those bots. `OFF`: a bot that sees the whole map never runs on a player's computer. |
| `WINBOLO_HIDE_CLIENT_BOT_HOST_MSG` | `OFF` | `ON` hides the newswire message that says how many of the server's bots this computer runs. The Bot Host itself still runs. |
| `WINBOLO_HIDE_LOBBY_BOT_HOSTS` | `OFF` | `ON` hides the Bot Hosts list in the lobby. The Bot Host max bots setting in Settings stays, and System Info still shows each bot's host. |

```bash
cmake -B build -S . -DWINBOLO_BOTHOST_OFFICIAL_ONLY=OFF
```

## Release builds and debug symbols

Release builds should include debug information so that Sentry crash reports contain symbolicated stack traces. The key is to build with optimizations **and** debug symbols, then upload those symbols to Sentry.

A `RelWithDebInfo` build also reads the debug switches by default (see [Debug switches](#debug-switches)): the environment variables that script the game, the Log Viewer and the Map Editor for testing. A build for players must not read them, so the desktop commands below configure with `-DWINBOLO_DEBUG_SWITCHES=OFF`. The configure step prints `Debug switches: OFF` to confirm it.

### Windows (MSVC)

Use the `RelWithDebInfo` configuration to get optimized binaries with `.pdb` files:

```bash
cmake -B build -S . -DWINBOLO_DEBUG_SWITCHES=OFF -DSENTRY_DSN="https://..."
cmake --build build --config RelWithDebInfo
```

This produces `.exe` files alongside `.pdb` debug symbol files in `build/RelWithDebInfo/`.

### Linux

Build with `RelWithDebInfo` to embed DWARF debug info in the ELF binaries:

```bash
cmake -B build -S . -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DWINBOLO_DEBUG_SWITCHES=OFF -DSENTRY_DSN="https://..."
cmake --build build -j$(nproc)
```

The resulting binaries in `build/` contain embedded DWARF sections that `sentry-cli` can extract.

### macOS

Build with `RelWithDebInfo` to generate `.dSYM` bundles:

```bash
cmake -B build -S . -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DWINBOLO_DEBUG_SWITCHES=OFF -DSENTRY_DSN="https://..."
cmake --build build -j$(sysctl -n hw.ncpu)
```

The `.dSYM` bundles are generated alongside the binaries in `build/`.

### iOS

Generate an Xcode project and build a Release or RelWithDebInfo archive:

```bash
cmake -B build-ios -S . -G Xcode \
    -DCMAKE_SYSTEM_NAME=iOS \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0
```

Build in Xcode with the Archive action or a Release configuration. The `.dSYM` files will be in the Xcode derived-data `Build/Products/` directory.

The iOS app never reads the debug switches, whatever the configuration, so it needs no `-DWINBOLO_DEBUG_SWITCHES=OFF`.

### Android

No special build type configuration is needed. The Sentry Gradle plugin (`io.sentry.android.gradle`) automatically uploads native debug symbols (`.so` files for each ABI) during `assembleRelease`:

```bash
cd android
./gradlew assembleRelease
```

Ensure `SENTRY_AUTH_TOKEN` is set in the environment or in `~/.sentryclirc` so the plugin can authenticate.

The Android build (`android/app/CMakeLists.txt`) never reads the debug switches, in a debug or a release build.

The runtime crash-reporting DSN is not committed. Supply it via the `SENTRY_DSN`
environment variable or a `sentry.dsn=` line in `android/local.properties` (both
untracked); Gradle injects it into the manifest's `io.sentry.dsn` meta-data and
passes it to the native build as `-DSENTRY_DSN`. When unset it resolves to empty
and the Sentry SDK stays disabled.

## Signing and notarization (macOS)

For a build that runs on machines other than the one that built it, the three macOS app bundles (`WinBolo.app`, `MapEditor.app`, `Log Viewer.app`) and the `WinBoloDS` dedicated-server CLI binary all need to be code-signed with a Developer ID Application certificate, notarized by Apple, and stapled so Gatekeeper accepts them offline. The `sign_macos` target handles all signing; the `package_macos` target builds a single notarized DMG containing everything.

### One-time setup

1. **Apple Developer Program membership** ($99/yr).

2. **Install a "Developer ID Application" certificate** in your login keychain (Apple Developer portal → Certificates → Developer ID Application). Verify with:

   ```bash
   security find-identity -p codesigning -v
   ```

   You should see at least one `Developer ID Application: <Your Name> (TEAMID)` entry.

3. **Generate an app-specific password** at [appleid.apple.com](https://appleid.apple.com/) → *Sign-In and Security* → *App-Specific Passwords*. Then stash it in the keychain as a `notarytool` profile:

   ```bash
   xcrun notarytool store-credentials winbolo-notary \
       --apple-id "your@apple.id" \
       --team-id  "YOURTEAMID" \
       --password "xxxx-xxxx-xxxx-xxxx"
   ```

   The profile name `winbolo-notary` matches the script's default; override with `APPLE_NOTARY_PROFILE` if you want a different name.

### Signing a build

After a normal build, run:

```bash
cmake --build build --target sign_macos
```

Or invoke the script directly with an alternate build directory:

```bash
scripts/sign_macos.sh build
```

For each `.app` in the build directory, the script:

1. Runs `codesign` with `--options runtime` (hardened runtime), `--timestamp`, `--deep`, and the entitlements at `src/gui/sdl3/platform/winbolo.entitlements`.
2. Verifies the signature with `codesign --verify --deep --strict`.
3. Zips the bundle and submits it to Apple via `xcrun notarytool submit --wait` (typically 1–5 minutes per bundle).
4. Staples the notarization ticket with `xcrun stapler staple` and runs `spctl --assess` to confirm Gatekeeper accepts it.

The `WinBoloDS` CLI binary is also signed (hardened runtime + entitlements + timestamp). A bare Mach-O cannot have a notarization ticket stapled to it, so its notarization is deferred to the DMG-level submission in `package_macos` — that single submission covers every signed binary inside the DMG.

The script auto-detects the first `Developer ID Application` identity from the keychain. To force a specific identity, set:

```bash
export APPLE_DEVELOPER_ID_APPLICATION="Developer ID Application: Your Name (TEAMID)"
```

### Entitlements

The bundles and `WinBoloDS` are signed with the entitlements in `src/gui/sdl3/platform/winbolo.entitlements`:

- `com.apple.security.network.client` — outbound connections to trackers and peers.
- `com.apple.security.network.server` — listening UDP socket for inbound peer traffic.
- `com.apple.security.cs.allow-jit` — LuaJIT compiles bot brains to machine code at run time. Without it the process is killed on the first compiled trace.
- `com.apple.security.cs.allow-dyld-environment-variables` and `com.apple.security.cs.disable-library-validation` — the Steam client loads its overlay library into the game through `DYLD_INSERT_LIBRARIES`, and that library is signed by Valve. Without both, the Steam overlay and rich presence do not work in a signed build.
- `com.apple.security.device.audio-input` — voice chat records from the microphone. Under the hardened runtime, macOS refuses microphone access to a process without this entitlement and does so silently: the permission prompt never appears, the device delivers silence, and SDL reports no error. The usage string shown in the prompt comes from `NSMicrophoneUsageDescription` in `src/gui/sdl3/platform/Info.plist.in`. An unsigned development build is not subject to the hardened runtime, so the prompt appears there even without the entitlement.

No file-access entitlements are requested.

### Troubleshooting

- **"No Developer ID Application certificate found"** — the certificate isn't installed, or it's in a non-default keychain. Re-check `security find-identity -p codesigning -v`.
- **Notarization rejected** — fetch the detailed log from Apple's notary service:

  ```bash
  xcrun notarytool log <submission-id> --keychain-profile winbolo-notary
  ```

  The submission ID is printed at the top of the `notarytool submit` output. Common causes are unsigned dylibs inside the bundle (the `codesign --verify` step normally catches these first) or a missing hardened-runtime flag on a nested binary.
- **`spctl --assess` fails after stapling** — the staple succeeded but Gatekeeper still rejects. Almost always means the bundle was modified after stapling; rebuild and re-run `sign_macos`.

## Packaging a distribution DMG (macOS)

The `package_macos` target builds a single Gatekeeper-clean `WinBolo.dmg` installer containing all three apps, the `WinBoloDS` dedicated-server binary, a `Licence` folder (`LICENSE`, `LICENSE-EXCEPTION.md` and `THIRD_PARTY_NOTICES.md`), and an `/Applications` drop-link. End users drag `WinBolo.app`, `MapEditor.app`, and `Log Viewer.app` into `Applications`; server operators copy `WinBoloDS` wherever they prefer (e.g. `/usr/local/bin`) and run it from a terminal or under launchd.

### Prerequisite

Install `create-dmg` once:

```bash
brew install create-dmg
```

Signing prerequisites are the same as `sign_macos` above — the same Developer ID certificate and `winbolo-notary` keychain profile are reused.

### Building the DMG

After a normal Release build:

```bash
cmake --build build --target package_macos
```

`package_macos` depends on `sign_macos`, so all four targets are signed first if they aren't already. The script then:

1. Stages the signed apps, `WinBoloDS` and the `Licence` folder into a temporary directory.
2. Runs `create-dmg` to build `WinBolo.dmg` with an icon-arranged window and `/Applications` drop-link.
3. Signs the DMG with `codesign --timestamp`.
4. Submits the DMG to Apple via `xcrun notarytool submit --wait`. A single notarization covers every signed binary inside, including `WinBoloDS`.
5. Staples the ticket onto the DMG and runs `spctl --assess --type install` to confirm Gatekeeper accepts it.

The finished `WinBolo.dmg` is placed in the build directory.

### Shipping the dedicated server

`WinBoloDS` is shipped as a bare CLI binary inside the DMG rather than wrapped in a `.app`. Server operators normally:

```bash
hdiutil attach WinBolo.dmg
cp /Volumes/WinBolo/WinBoloDS /usr/local/bin/
hdiutil detach /Volumes/WinBolo
```

Because the binary was signed with the hardened runtime and the DMG was notarized by Apple, the copied binary launches without Gatekeeper prompts on first run — the quarantine attribute resolves against the stapled DMG ticket.

## Uploading debug symbols to Sentry

After building with debug info, upload symbols so Sentry can symbolicate crash reports.

### Prerequisites

1. Install `sentry-cli`: https://docs.sentry.io/cli/installation/
2. Set `SENTRY_AUTH_TOKEN` in your environment (create one at https://sentry.io/settings/auth-tokens/)

### Using the upload script

A convenience script is provided at `scripts/upload-sentry-symbols.sh`:

```bash
./scripts/upload-sentry-symbols.sh \
    --org your-org \
    --project winbolo \
    --path build/
```

This runs `sentry-cli upload-dif --include-sources` on the given path. It works for all desktop platforms — the CLI auto-detects the symbol format:

| Platform | What gets uploaded | Build path |
|----------|-------------------|------------|
| Windows (MSVC) | `.pdb` files | `build/RelWithDebInfo/` |
| macOS | `.dSYM` bundles | `build/` |
| Linux | ELF binaries with DWARF | `build/` |
| iOS | `.dSYM` bundles | Xcode derived-data `Build/Products/` path |

### Manual upload

You can also run `sentry-cli` directly:

```bash
sentry-cli upload-dif \
    --org your-org \
    --project winbolo \
    --include-sources \
    build/
```

### Android

Android symbol uploads are automatic. The Sentry Gradle plugin handles native symbol upload during `assembleRelease` — no manual `sentry-cli` invocation is needed.

### iOS

Upload the `.dSYM` files from your Xcode build:

```bash
./scripts/upload-sentry-symbols.sh \
    --org your-org \
    --project winbolo \
    --path ~/Library/Developer/Xcode/DerivedData/winbolo-*/Build/Products/Release-iphoneos/
```

Alternatively, add a Run Script build phase in Xcode to automate this on every archive build.
