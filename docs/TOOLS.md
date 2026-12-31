# Developer tools

Helpers that exist in the repo but aren't part of a normal build, and so are
easy to miss. Everything here is for working *on* WinBolo — the shipping
binaries (`WinBolo`, `WinBoloDS`, `LogViewer`, `MapEditor`, `WinBoloHeadless`,
`BrainTest`, `winbolo_gym`) are covered by
[BUILDING.md](BUILDING.md#build-targets) instead.

| Tool | What it's for |
|------|---------------|
| [`MakeTileTestMap`](#maketiletestmap) | Writes a `.map` exercising the terrain-shape lookups |
| [`WbvRender`](#wbvrender) | Draws a round log (`.wbv`) to video frames with no window, for ffmpeg |
| [`wbvsummary`](#wbvsummary) | Describes a `.wbv` recording as JSON, for WinBolo.net |
| [`tools/dump_lang_en.py`](#toolsdump_lang_enpy) | Regenerates `data/lang/en.txt` and `lang_names.inc` |
| [`tools/stamp_mod_updated.py`](#toolsstamp_mod_updatedpy) | Keeps the `updated` time of the shipped scenario scripts current |
| [`tools/validate_lang.py`](#toolsvalidate_langpy) | Checks a translation against the English source |
| [`tools/test_lang_roundtrip.py`](#toolstest_lang_roundtrippy) | Proves `en.txt` round-trips against `langTable[]` |
| [`tools/gen_countries.py`](#toolsgen_countriespy) | One-shot generator for the country-name strings |
| [`tools/gen_word_filter.py`](#toolsgen_word_filterpy) | Regenerates the offensive word filter's table |
| [`tools/build_scene3d_shaders.py`](#toolsbuild_scene3d_shaderspy) | Regenerates the 3D view's committed shaders |
| [`tests/sdl_gpu_web/build_test_shaders.py`](#testssdl_gpu_webbuild_test_shaderspy) | Regenerates the SDL GPU test's shaders |
| [`scripts/analyze_optimize_log.py`](#scriptsanalyze_optimize_logpy) | Summarises GoalHunter brain timings from `optimize.log` |
| [Fixture capture entries](#fixture-capture-entries) | Regenerate committed test fixtures on demand |
| [Headless test harness](#headless-test-harness) | Scripted server + bot scenario tests |
| [`tools/fit_brain_cost_table.py`](#model-clock-runs-and-toolsfit_brain_cost_tablepy) | Recalibrates the model clock's cost table (`-brain-model-clock`) |

---

## MakeTileTestMap

`src/mapeditor/tools/make_tile_test_map.c` — writes a small `.map` that puts
the terrain-shape lookups in `src/bolo/screencalc.c` next to reference versions
of the same layout, so their edge cases can be eyeballed in the game or the map
editor.

The layouts these functions get wrong are specific and rare, which makes them
hard to hit by hand on a real map. Each demo is a matched pair: a river mouth at
the coast with and without a bridge on the mouth square, a boat beside water and
beside a bridge, and a river cross with and without a road on its centre. Both
halves of a pair are drawn from the same shape, so anywhere they differ is the
lookup reading a road as dry land.

```bash
cmake --build build --target MakeTileTestMap
./build/MakeTileTestMap tile_test.map
```

`EXCLUDE_FROM_ALL`, so it never builds unless named. It resolves every marked
square through the real `screenCalc*` functions and prints the tile each one
gives, so the comparison can be made without launching anything, then reads the
file back through `mapRead` to check it parses.

Two things to know when reading its output:

- **`mapRead` recentres the map**, so the coordinates you see in game are not
  the ones the program wrote. It works the shift out from the land bounding box
  and prints the in-game coordinates.
- **Not every reported difference is a defect.** In the stock tile sheet all
  nine `DEEP_SEA_*` tiles are the same flat water, differing only in where a
  handful of speckles sit (7–19 pixels of 256), so a difference there is
  invisible in practice. The `RIVER_*` family does have genuinely distinct
  shapes, and a difference there is real.

To add a case, paint it with `paint()` using the ASCII notation at the top of
the file (`R` river, `O` road, `D` deep sea, `B` boat, `G` grass) and add a
`report()` line.

It links `tests/unit/test_stubs.c` for the frontend / winbolonet / natPortMap
defaults, the same way `WinBoloUnitTests` does — `bolo_static`'s map TU reaches
back into the server sim, so lighter link sets don't resolve.

It lives under `src/mapeditor/` rather than `tools/` because it needs bolo's
T2 map-data headers (`bolo_map.h`, `starts.h`, `bases.h`, `pillbox.h`) and the
editor's map-render math — the scope of the `mapeditor` privileged exception in
[architecture/include-rules.md](architecture/include-rules.md#srcmapeditor-1). `tools/` is a public-only
directory (T1 + T3 + T4), so putting it there would have meant a new
undocumented T2 exception.

## WbvRender

`src/tools/wbv_render.c` — reads a round log (`.wbv`) and writes video frames,
as PNG files or as raw `rgb24` on stdout, so ffmpeg can make a clip of a game,
for example a before-and-after pair of a change. It never opens a window: SDL
runs on its `dummy` video driver and the log viewer's embedded reel draws
with a software renderer into memory. The drawing is the viewer's own (the
same code the lobby recap and its GIF export use), so the frames look like the
Log Viewer at 1x, tank names included.

```bash
cmake --build build --target WbvRender      # or MSBuild build/WbvRender.vcxproj
./build/WbvRender round.wbv -out frames -from 60 -to 70
ffmpeg -framerate 50 -i frames/frame_%06d.png -c:v libx264 -pix_fmt yuv420p -crf 20 clip.mp4
```

Or with no files between them (WbvRender prints the frame size on stderr):

```bash
./build/WbvRender round.wbv -out - -from 60 -to 70 -follow Bob | \
  ffmpeg -f rawvideo -pixel_format rgb24 -video_size 640x480 -framerate 50 \
         -i - -c:v libx264 -pix_fmt yuv420p -crf 20 clip.mp4
```

Or with WbvRender starting ffmpeg itself (ffmpeg must be on the PATH, or
`WINBOLO_FFMPEG` in the environment the command that runs it):

```bash
./build/WbvRender round.wbv -video clip.mp4 -from 60 -to 70 -follow Bob
```

| Option | Meaning |
|--------|---------|
| `-out <dir>` / `-out -` | PNG frames `frame_000000.png`, ... in `<dir>`, or raw `rgb24` frames on stdout |
| `-video <file>` | Start ffmpeg and write the frames into a video: H.264, `yuv420p`, no sound. The frame size must be even. Not with `-out` |
| `-crf <n>`, `-preset <name>` | libx264's quality (0 to 51, default 18) and preset (`ultrafast` to `placebo`, default `slow`) for `-video`; not without it |
| `-from <sec>`, `-to <sec>` | The part of the game to draw, from the start of the game (`75`, `75.5` or `1:15.5`); the default is all of it |
| `-fps <n>` | Frames per second of replay time, 1 to 200 (default 50, one frame a tick) |
| `-view x y w h` | A fixed view: the top-left map square and the size in squares. The view must stay on the map: `x + w` and `y + h` are 255 or less, so the last row and column, square 255, are never shown |
| `-follow <player>` | Follow a player, by name or by player number; the players are listed on stderr. A name or a number of a player who joins later works from the frame they have a tank. With neither `-view` nor `-follow`, the view follows the lowest-numbered player who has a tank |
| `-size w h` | The view size in squares when there is no `-view` (default 40 by 30, 640x480 pixels) |
| `-self <name>` | Draw the round from this player's side: allies green, enemies red |
| `-scale <n>` | Make each pixel `n` by `n` |
| `-panels` | Draw the scenario's panel square, status line and announcement over the frames, as the followed player had them: the square in the top-left corner and the text beside it |
| `-quiet` | No progress lines on stderr |

Things to know:

- **Frame times are replay times.** One log entry is one tick, 20 ms of play,
  and frame `n` is the tick `n * 50 / fps` after the first frame. The speed of
  the machine changes how long the run takes, never what a frame shows.
- **The data folder must be beside the program**, as for the Log Viewer. The
  build copies `data/` and the SDL libraries next to `WbvRender`.
- **Nothing in the frames comes from the preferences.** The preference file is
  opened for the view size only, and WbvRender replaces that value before the
  first frame. The frames use the viewer's defaults, so two machines draw the
  same log the same way.
- **The drawing's clock is the recording's.** The scenario markers' pulse and
  the newswire go by where the recording stands, so the same span gives the
  same frames on every run.
- `EXCLUDE_FROM_ALL`, so it builds only when named. Its argument parsing and
  frame timing have a unit test: `WinBoloUnitTests --test wbv_render_args_and_frame_ticks`.

### Director scripts (`-script`)

```bash
./build/WbvRender -script cut.txt                 # the pictures the script names
./build/WbvRender -script cut.txt -video cut.mp4  # and the whole run as one video
```

A director script is a text file that names shots: a span of a recording, the
view it is drawn in, a camera, text, images, fades and cross-fades, and cards
(a backdrop with text and no recording). The format, with every line it takes,
is the comment at the top of `src/director/director_file.h`; the reader, the
map camera and the pixel work on the pictures are in `src/director/` and have
unit tests (`WinBoloUnitTests --test director_file_parse` and the other
`director_file_*` and `director_pixels` tests). `wbv_render_script.c` draws the
shots through the embedded reel (`lv_embed_shot.c` holds the calls it adds:
the map at any zoom and place, the skin, the players by name; `lv_embed_3d.c`
the Log Viewer's 3D view for `view 3d` and `change` shots). Paths in the
script are from the script's folder; a font or picture not found there is
looked for beside WbvRender.

| Option | Meaning |
|--------|---------|
| `-script FILE` | Draw the script's shots. No input file: the script names the recordings, times and where the pictures go |
| `-video <file>` | The whole run as one video, as the script's `video` line |
| `-script-skip-unbuilt` | Leave out `view 3d` and `change` shots, with a warning, when no graphics device can be made for them, rather than stop |
| `-quiet` | No progress lines on stderr |

The shots it draws:

- **`view map`**: the 2D map at any zoom, not only the viewer's steps, with
  pillbox numbers and tank names; `mapcam` lines follow a tank, look at a
  place or show the whole land, and glide between them. At a whole zoom the
  art's pixels are copied as they are; at any other the map is drawn at the
  zoom rounded up and made smaller with linear filtering.
- **`view classic`**: the game's own window (the Log Viewer's grave key) at
  a whole zoom, following the shot's player with the game's camera or placed
  by `mapcam follow` and `look` lines, its newswire as the recording gives it
  from the start.
- **`hud on`** on a map shot: the game's panels round the map, cut from the
  classic window of the same moment.
- **`panel on`** on a map or classic shot: the scenario's panel square,
  status line and announcement as the followed player had them, as `-panels`
  draws them, over the game's panels when `hud on` is there too. Fades and
  cross-fades cover them.
- **`view 3d`**: the Log Viewer's 3D view at the shot's `quality` in its
  `skin3d`, with `camera` lines that follow a tank, track one, look at a place
  from above and glide between them; `own` says whose side the tanks are
  coloured for (in a shot with a `change`, `own3d` gives the 3D part a player
  of its own; a plain 3d shot does not take it), and `mines` whether the mines
  show. Each 3d shot gets a 3D view of its own, built whole before its
  warm-up, and that is drawn once for every entry of the warm-up and the shot,
  so smoke, wrecks and tracks are there at FROM. A picture between two entries
  is drawn at its own moment.
- **`change`** on a map or 3d shot: the turn between the map and the 3D view
  and back, as the viewer's grave key does it, at the line's time and over its
  seconds. The 3D view is drawn from the warm-up before the first change to
  it; through the change the 3D picture is laid over the map.
- **`card`**: a backdrop, images and text.
- Text, images, `frame` (the view as a window in the picture), `fadein`,
  `fadeout`, `crossfade`, `sequence`, `video`, `shotvideo` and `join` work on
  every shot.

A script with no `view 3d` shot and no `change` line runs on SDL's dummy video
driver with the software renderer, so the same script gives the same pixels on
any machine. A script with either runs through the graphics card for the whole
run, its map and card shots too: SDL's GPU renderer with no window, on the
`offscreen` video driver on Linux and Windows. On macOS it uses the usual video
driver with a hidden window. A 3D picture can differ by a few levels between
graphics cards and drivers, and a map shot in such a run can sit a pixel off
the same shot drawn in a run without 3D, where the map is scaled. With no
graphics device, or where SDL's video for one does not start (macOS with no
screen, say), WbvRender stops before the first picture, saying why, or with
`-script-skip-unbuilt` leaves the 3D shots out and draws the rest on the dummy
driver with the software renderer, as a script without 3D is drawn.
`WINBOLO_DEBUG_SKIN3D` and `WINBOLO_SCENE3D_QUALITY` are not used by a script:
the file alone says how a 3d shot looks. A run on software Vulkan (llvmpipe)
works but is slow; a graphics card is much faster.

Everything a script names (recordings, skins, fonts, pictures, ffmpeg when a
video is asked for) is checked before the first picture is drawn, so a
mistake in it costs no time. A script is trusted, as a shell script is: it
names the files that are read, written and removed, and its `ffmpeg` line
names a program that is run, so read a script from someone else before
drawing it.

## tools/dump_lang_en.py

Generates the canonical English translation file and the parallel C lookup
table from the two sources of truth:

- `src/gui/lang.h` — symbolic ID to integer enum
- `src/gui/sdl3/lang.c` — integer enum to English string

Outputs `data/lang/en.txt` and `src/gui/sdl3/lang_names.inc`. Both are
deterministic and idempotent: re-running with no source changes produces
byte-identical files.

```bash
python3 tools/dump_lang_en.py            # regenerate
python3 tools/dump_lang_en.py --check    # verify without writing
```

Run it after adding or renaming a `STR_*` id. The `unit.lang_name_table` test
guards the generated table — it once shipped with `K_LANG_NAME_TABLE_SIZE` one
larger than the real array, which walked `resolveName`'s `bsearch` off the end
and crashed at startup for every non-English user.

## tools/stamp_mod_updated.py

Keeps the `updated` field of every shipped scenario script current. The
shipped scripts are `data/mods/*.lua`, `data/maps/*.scenario.lua` and
`data/maps/tutorials/*.scenario.lua`;
`tests/scenario` fixtures are never touched. The field and its form
(`"YYYY-MM-DDTHH:MMZ"`, UTC) are described in
[SCENARIO_API.md](SCENARIO_API.md#author-and-updated).

```bash
python3 tools/stamp_mod_updated.py           # stamp what changed vs HEAD
python3 tools/stamp_mod_updated.py --check   # verify; exit 1 on a failure
python3 tools/stamp_mod_updated.py --init    # add missing fields from git log
```

Run it before committing a change to a shipped script. Without a flag it
writes the current UTC time into every shipped file that differs from HEAD,
and adds the `updated` line (and an `author` line, `--author`, default
`WinBolo`) after the `api` line where a file has none.

`--check` needs no clock and no tolerance:

1. Each shipped file states an author and a valid `updated` that is not more
   than a day in the future.
2. A file that differs from HEAD must change its `updated` line in that
   same diff.
3. Otherwise the last commit of any kind that touched the file, a merge
   included, must have changed its `updated` line against its first parent.
   So an edit made while resolving a merge is checked too.

Only the `scenario` table is read, from its opening line to the first bare
`}` at column 0, and only the keys at the table's own field indent (the
`api` line's). An `updated = "..."` in a nested table or in code after the
table is neither read nor restamped.

File arguments are matched without regard to case on Windows.

So a commit that edits a shipped script without restamping it fails from
then on, until a later commit restamps it. Outside a git checkout the check
passes, with nothing to compare against. It is not wired into CTest, as
`dump_lang_en.py --check` is not.

## tools/make_tutorial_map.py

Writes `data/maps/tutorials/Tutorial.map`, the map the Tutorial scenario
plays on, and rewrites the `LAYOUT` block of
`data/maps/tutorials/Tutorial.scenario.lua` between its `BEGIN LAYOUT` and
`END LAYOUT` lines, so the script and the map always name the same squares.
The map is not edited by hand: a change to a station goes into the
generator, which is then run again.

```bash
python3 tools/make_tutorial_map.py
```

Running it on an unchanged checkout writes the same bytes, so the two files
can be checked against the generator at any time. After a run that changed
the script, `tools/stamp_mod_updated.py` restamps it; the `tutorial_*`
arenas under `tests/scenario` read the shipped script and map, so run
`python3 tests/scenario/run_gate.py --build <dir> --only tutorial_` after a
change.

## tools/validate_lang.py

Validates a translation file against the canonical English source. Catches what
a translator is likely to introduce:

- unknown ID (a typo of a `STR_`/`MESSAGE_` name) — **fail**
- duplicate ID — **fail**
- placeholder-token multiset mismatch — **fail**
- missing ID — **warn** (the runtime falls back to English, so it isn't fatal)

```bash
python3 tools/validate_lang.py data/lang/de.txt
python3 tools/validate_lang.py --en data/lang/en.txt data/lang/de.txt
```

## tools/test_lang_roundtrip.py

Verifies `data/lang/en.txt` round-trips byte-for-byte against `langTable[]` in
`src/gui/sdl3/lang.c`, mirroring the C loader's per-line parse rules.

```bash
python3 tools/test_lang_roundtrip.py
```

It exists for one specific failure: several real labels end in a space (`"Map
Name: "`), so a loader that strips trailing whitespace corrupts them silently.
Any whitespace tampering shows up here immediately.

## tools/gen_countries.py

One-shot generator for the `STR_COUNTRY_*` strings, keyed by the two-letter
flag basenames in `data/flags/`. From `data/flags/countries.csv` it rewrites
marked regions in `src/gui/lang.h` and `src/gui/sdl3/lang.c`, and regenerates
`src/gui/sdl3/countries.inc` in full.

```bash
python3 tools/gen_countries.py
```

Only needed when the flag set changes. It edits inside marked regions, so keep
those markers intact.

## tools/gen_word_filter.py

Generates `src/bolo/word_filter_data.inc`, the table of words the Hide
Offensive Words setting hides (`src/bolo/word_filter.c`). The table is
committed and compiled in; the build does not generate it. Its inputs are:

- `src/third_party/ldnoobw/` — the upstream word lists, one file per language,
  unmodified. `SOURCE.txt` there names the commit and says how to update them.
- `tools/word_filter_remove.txt` — false positives. A bare term is taken out
  of the table; `code: term` keeps the term but leaves it shown while the
  interface language is `code`.
- `tools/word_filter_add.txt` — terms of our own, hidden in every language.

```bash
python3 tools/gen_word_filter.py            # regenerate
python3 tools/gen_word_filter.py --check    # verify without writing
```

Run it after changing any input. A term is hidden only while a language whose
list it is on is in use, which is English plus the interface language; the
header of the script says which lists are used and why. A new translation in
`data/lang/` needs a row in `LANGUAGES` there and its code in
`word_filter_game_text_unchanged` (`tests/unit/test_word_filter.c`).

That test runs every translation's text and every bot name through the filter
and fails on any line the filter changes. When it fails, the changed lines it
prints are the entries to add to `tools/word_filter_remove.txt`. The
`word_filter_table_sorted_and_folded` test fails if the script's case folding
and `wordFilterFoldCp` in `word_filter.c` no longer agree.

## tools/build_scene3d_shaders.py

Compiles the 3D view's HLSL shaders (`src/gui/sdl3/scene3d/shaders/`) into the
files the builds compile. The outputs are committed and the build does not run
it (except `--gles-js`, below), so no shader compiler is a build dependency.
Re-run it after editing a shader and commit the source and the outputs
together. Each mode writes one file:

| Mode | Writes | Needs |
|------|--------|-------|
| (none) | `src/gui/sdl3/scene3d/scene3d_shaders.inc`: SPIR-V, DXIL and MSL for the desktop, and `scene3d_shaders_metal.inc` as `--metal` does | `glslc`, `dxc`, `spirv-cross` |
| `--metal` | `src/gui/sdl3/scene3d/scene3d_shaders_metal.inc` alone: the scene's fragment shader as Metal draws with it, built as three (everything but water, water, white water) | `glslc`, `spirv-cross` |
| `--gles` | `src/gui/sdl3/scene3d/scene3d_shaders_gles.inc`: GLSL ES 3.00 for WebGL2 | `glslc`, `spirv-cross` |
| `--wgsl-inc` | `src/wasm/scene3d_shaders_wgsl.inc`: WGSL, which the web build's 3D view uses | `glslc`, `naga` |
| `--wgsl` | `src/wasm/web/js/webshader_wgsl.js`: GLSL and WGSL of every shader and of the shader test's own smaller builds, for `webshader.html` alone | `glslc`, `spirv-cross`, `naga` |
| `--gles-js FILE` | the GLSL in `scene3d_shaders_gles.inc` as a script | nothing |

```bash
python3 tools/build_scene3d_shaders.py --wgsl-inc            # regenerate
python3 tools/build_scene3d_shaders.py --wgsl-inc --check    # verify without writing
```

Apple's compiler for its own GPUs has stopped on MSL this script wrote without
complaint, which no other platform's build shows. After a change to either
file's MSL, build on a Mac and run `ctest -R scene3d_metal_pipelines`, which
makes every pipeline of the 3D view on the Mac's GPU.

Each tool is taken from the `GLSLC`, `DXC`, `SPIRV_CROSS` or `NAGA`
environment variable, then `PATH`, then the usual install places (the Android
NDK for `glslc`, the Vulkan SDK or a build directory for `spirv-cross`; the
script's header says how to build `spirv-cross` from source). `naga` is
`naga-cli` (`cargo install naga-cli`). `--gles-js` is what the web build runs
under `WINBOLO_WEB_GPU_TESTS` to give `webshader.html` its sources; it needs no
tools. `webshader_wgsl.js` stays committed because the shader test's smaller
builds are in no other file.

## tests/sdl_gpu_web/build_test_shaders.py

Writes `tests/sdl_gpu_web/gputest_shaders.inc` from the HLSL in
`tests/sdl_gpu_web/shaders/`: SPIR-V for the native SDL GPU test and WGSL for
the web build's (`?gpu1`), numbered as `build_scene3d_shaders.py` numbers the
3D view's WGSL. Needs `glslc` and `naga`, found the same way; `--check`
reports whether the file would change.

```bash
python3 tests/sdl_gpu_web/build_test_shaders.py
```

## scripts/analyze_optimize_log.py

Summarises the `optimize.log` the GoalHunter brain appends to, per BrainTest
session: tick-total distribution (worst, mean, p95), per-phase timings
(`threat.update`, `update_pool_cache`, `dij sched`, …) and pool-6 cache-miss
diagnostics.

```bash
python3 scripts/analyze_optimize_log.py                 # latest session
python3 scripts/analyze_optimize_log.py --session 0     # oldest
python3 scripts/analyze_optimize_log.py --all
python3 scripts/analyze_optimize_log.py path/to/optimize.log
```

Its module docstring advertises a `--top N` flag that the argument parser
doesn't define; passing it is an error.

The log is append-only, so sessions accumulate; boundaries are found by
`===TICK 1===` blocks and the latest is analysed by default.

## wbvsummary

`src/tools/wbvsummary/` — reads one `.wbv` recording and writes
`summary.json` (players, teams, statistics, events, ownership, the result,
awards and highlights for each round) and `tracks.json` (tank positions,
map changes and the opening map of the main round). WinBolo.net runs it on
every recording a game server uploads. It is headless: the log viewer's
decoder (`src/logviewer`) with no window, plus `src/logviewer/lv_summary.c`.
The output is described field by field in
[summary-format.md](summary-format.md).

```bash
wbvsummary [--out-dir DIR] [--no-tracks] [--pretty]
           [--max-inflated-mb N] [--max-events N] <file.wbv>
wbvsummary --map <file.map>        # the map as the game loads it, with its canon_hash
wbvsummary --version | --format-version
```

With `--out-dir` it writes `DIR/summary.json` and `DIR/tracks.json`, each
to a new file of its own in `DIR` first (`.summary.json.XXXXXX`, so two runs
sharing `DIR` do not write into each other's) and then renamed into place; a
run that fails leaves neither name in place, not even an older run's file.
Without it, `summary.json` goes to
stdout and no tracks are written. Errors go to stderr as one
`wbvsummary: ...` line. Exit codes: 0 done (a recording that stops part way
is still 0, with `decode.status` "truncated"), 1 bad arguments, 2 the file
cannot be read or is not a recording (or a map the game would refuse), 3 a
`log.dat` version it does not know, 4 the recording cannot be decoded at
all, 5 over a limit (the input file or `log.dat` larger than
`--max-inflated-mb`, default 768), 6 the output cannot be written.

Memory: the tool holds the input file, a copy of it for the decoder, and
`log.dat` inflated, each of them at most `--max-inflated-mb`. A recording a
server wrote is a few megabytes and inflates to a few tens. The most a
crafted file can make the tool hold is about three times the limit (2.3 GB
at the default), so a host that runs it on uploads sets the limit to what it
can spare.

Two ways to build it:

```bash
# In a normal tree, alongside everything else.
cmake --build build --target wbvsummary

# On its own: fetches only zlib and cJSON.
cmake -B build-wbvsummary -S src/tools/wbvsummary -DCMAKE_BUILD_TYPE=Release
cmake --build build-wbvsummary
```

The tests are the `wbvsummary_*` entries in `WinBoloUnitTests`: the goldens
for each recording under `tests/fixtures/wbv` compared byte for byte,
determinism, privacy (a version 0 recording carrying an address), `--map`
against each fixture's map, the limits, a truncated log and the refusals.
`tests/fuzz/fuzz_summary.c` fuzzes it; the standalone project builds it
with `CC=clang` and `-DWBVSUMMARY_FUZZ=ON`, and a `WB_FUZZ` tree builds it
too.

## Fixture capture entries

Four entries in `WinBoloUnitTests` regenerate committed fixtures rather than
assert anything. They are deliberately **omitted from CTest** and run only by
name — running them rewrites files under `tests/fixtures/`, so check the diff
afterwards.

```bash
./build/WinBoloUnitTests --test wire_corpus_capture      # tests/fixtures/wire/
./build/WinBoloUnitTests --test wbv_v2_capture           # tests/fixtures/wbv/spectator_v2.wbv
./build/WinBoloUnitTests --test spectator_seed_capture   # tests/fixtures/wbv/spectator_seed.bin
./build/WinBoloUnitTests --test wbvsummary_capture       # tests/fixtures/wbv/*.summary.json, *.tracks.json
```

`wire_corpus_capture` runs a loopback session to regenerate the wire corpus the
differential codec test compares against. `wbv_v2_capture` drives the dedicated
server's writer to rewrite the `.wbv` reader gate's v2 fixture.
`spectator_seed_capture` captures a real ring keyframe and needs
`WB_WBV_FIXTURE_DIR` set. `wbvsummary_capture` rewrites the `wbvsummary`
goldens that `wbvsummary_goldens` compares byte for byte, and needs
`WB_WBV_FIXTURE_DIR` set too.

Regenerating a fixture makes the test that reads it pass by construction, so
only do it when the format genuinely changed, and say so in the commit.

## Headless test harness

`tests/` holds a Python harness that drives a real `WinBoloDS` plus one or more
`WinBoloHeadless` clients running Lua brains, then checks the outcome — bot
aim, diagonal corner-cutting, LGM wall shots, tree seeking and so on, each with
a `generate_*_map.py` that builds its arena.

`run_test.py` is the multi-scenario driver. Its `--test` takes one of a fixed
set of names (`connect`, `movement`, `terrain_speed`, `shell_fire`,
`late_join`, … plus numbered ids like `2.10`), not a free-form string:

```bash
python3 tests/run_test.py --build-dir build-linux --test all
python3 tests/run_test.py --test terrain_speed --ticks 400 --verbose
```

The bot-behaviour scenarios are **separate standalone scripts**, not `--test`
names, each with its own hand-rolled `--ticks` / `--build` arguments:

```bash
python3 tests/corner_cut_test.py --ticks 4000 --build build-linux
python3 tests/aim_test.py
python3 tests/seek_trees_test.py
python3 tests/lgm_wallshot_test.py
python3 tests/boat_diagonal_test.py
python3 tests/brain_sandbox_test.py
```

Each has a matching `tests/generate_*_map.py` that builds its arena, and a
committed `.map` beside it.

See **[tests/README.md](../tests/README.md)** for the headless client's own
arguments, the brain API and how to add a scenario — that document is the
reference; this is only a pointer to it.

---

## Model clock runs and tools/fit_brain_cost_table.py

Two `WinBoloDS` flags for bot measurement runs. Neither is for real play.

- **`-brain-no-budget-kill`** gives each brain a 1000 ms budget. The watchdog
  never truncates a think, and the consecutive-crash kick is off. With
  `-seed`, `-brain-lua-seed` and the same map, the game is one canonical game
  on this PC. The brain still plans on the real clock (its capacity tier and
  the pill take time checks read wall ms), so the play is "this PC, no load".
- **`-brain-model-clock <profile>`** does the same, and the brain's clocks
  (`clock_us`, `os.clock`, `brain.lastThinkMs`, `brain.targetMs`) read MODEL
  time. A think's model ms = (a fixed cost, or a smaller one when the tank is
  dead, + the sum of unit cost x the C work counts: pill take v2 zone
  sections and the A* and Dijkstra heap pops) x the profile's speed.
  `brain.targetMs` uses the real formula, (20 - serial - reserve - 2) x
  runners / active bots, with the profile's fixed serial ms, reserve and
  runners (the reserve: see `-brain-sim-reserve` below). Integer math
  only, so the same seed gives the same game on any PC and any `-threads`,
  and the brain plans as on the profile's host. Speed > 1 = a slower host.
  There are three profiles, each set from one real machine:

  | Profile | Machine | Speed | Runners |
  |---|---|---|---|
  | `strong` | desktop Ryzen 5 5600, 6c/12t, Windows 10 (the calibration host) | 1.00 | 12 |
  | `medium` | basement Bot Host, i5-6600, 4c/4t, Linux | 1.27 | 4 |
  | `weak` | Acer laptop, i5-3317U, 2c/4t, Linux Mint 20.3 | 2.32 | 4 |

  Speed = the machine's sum of thread CPU ms over the sum of the cost
  table's model ms, for all thinks of the calibration game with the model
  clock off, divided by the same ratio on the desktop. Runners = the
  `-threads` of that game = the machine's logical cores. Measured
  2026-11-29 at 6514f4530. To place another machine, run the same game
  there and compare its ratio.
- **`-brain-model-kill on|off`** (BrainTest: `--brain-model-kill`), with
  `-brain-model-clock` only. `on` is the default with the model clock. A
  think is killed when its model elapsed ms reaches the model
  `brain.targetMs`. This is the rule of the real kill (wall elapsed ms
  against the real target), on model time. For the kill, the fixed think
  cost (the plain Lua work the C counts do not see) is charged as the think
  runs, in proportion to its Lua instructions (the budget hook's fires),
  full at the instruction count of a typical think; on a real host that
  time also passes over the whole think. The model ms the brain reads
  still has the whole fixed cost from the start. The check is made on each
  C work count and on each hook fire: the one that reaches the limit sets
  the budget hook to fire on the next Lua instruction. With a model target
  at or below the fixed cost x speed (for example weak, `-brain-sim-reserve
  6`, 16 bots: 2.97 ms against 3.09 ms), an alive think of a typical
  length or more (187 hook fires) is killed part way, at the fire where
  the share charged so far and its C work reach the target (fire 180 in
  that example with no C work). A shorter think with little C work can end
  with no kill. The server warns once when the target is that low. A think
  can also end with its model ms above the target and no kill, by up to
  the part of the fixed cost not charged yet: the brain then reads
  `brain.lastThinkMs` above `brain.targetMs` with `brain.wasKilled` false.
  `killbot.log` shows the whole model ms of a killed think, which can be
  above the sum that made the kill. The
  hook raises only at a safe point: while a brain C binding (other than
  `pcall`, `xpcall` or `coroutine.resume`) is on the stack, for example
  during a Lua callback from `gh_pt2_v2.c`, the hook waits until that C
  function returns. An error through a C binding can leave its state half
  made and crash a later think. The real kill can also fire in such a
  callback; the model kill does not. The brain VMs run with the LuaJIT JIT off, because LuaJIT calls no hook
  inside compiled code. The JIT changes only wall time, not model time or
  the game. The kill goes through the same `tick_budget_exceeded` path: the think stops,
  the bot sends no input that tick, `brain.wasKilled` is true on the next
  tick, the overrun count goes up and `killbot.log` gets a
  `KILLED (model)` line in model ms. A think stopped by the 1000 ms wall
  deadline gets a line with no "(model)", in wall ms. The kill uses model time only, so it
  lands at the same place in every run of a seeded game. Thus a weak
  profile game shows the kills a slow host gets. `off` gives the model runs
  from before this option: no think is killed, JIT on. The 1000 ms wall deadline
  still stops a hung think in both cases. With
  `WINBOLO_MODELCLOCK_NOHOOK=1` there is no hook, so no model kill.

With the model clock on, each think's real wall ms, thread CPU ms and model
ms go to `WINBOLO_MODELCLOCK_LOG` (default `modelclock.log` in the working
directory). The cost table is `src/bolo/brain_cost_table.h`, a generated C
header (no file to find or parse at run time, so WinBoloDS and BrainTest
always use the same numbers). To recalibrate, run a seeded game on the
calibration host with `WINBOLO_MODELCLOCK_LOG=mc.log` and
`-brain-no-budget-kill` (no `-brain-model-clock`), then:

```bash
python tools/fit_brain_cost_table.py --log mc.log --host "<host>" \
  --commit <sha> --run "<map, seed, ticks>"
```

Edit `PROFILES` in the script to change a host profile. Rebuild after.

### The sim reserve: `-brain-sim-reserve auto|<ms>`

The per-bot brain target keeps back a reserve for each frame's non-brain
work (the two sim half-steps, the serial bot stages, network send, mutex):
target = (20 - serial EWMA - reserve - 2 safety) x runners / bots, capped at
the budget. `WinBoloDS -brain-sim-reserve` and `BrainTest --brain-sim-reserve`
set it:

- **`auto`** (the default). Each running frame gives one sample, non-brain
  ms = the frame's whole work ms (not the sleep to the next 20 ms frame)
  minus its brain dispatch ms. An envelope follows it: a bigger sample sets
  it at once, a smaller one moves it down 2% of the gap per frame. Reserve =
  clamp(1.5 x env + 0.5, 1, 6) ms. For the first 50 frames of each round the
  reserve is 6 ms while the envelope collects data.
- **`auto` with `-brain-model-clock`**: no wall-clock measurement. A fixed
  reserve per profile, in integer us: clamp(1.5 x (300 us x speed) + 500 us,
  1000 us, 6000 us) = strong 1.000, medium 1.071, weak 1.544 ms.
- **`<ms>`**: that fixed reserve (0..20), live and model alike. `6` is the
  old fixed reserve and gives the old games bit for bit.

`WINBOLO_TICKPROF_LOG=<file>` writes one line per running frame: frame, game
tick, tick_ms, sim_ms, brain_ms, serial_ms, target_ms, reserve_ms, then per
bot `slot:think_ms:thinks:overruns`. reserve_ms is the reserve the next
frame's target uses; tick_ms - brain_ms is the sample the auto reserve takes.

---

## Not covered here

- **Shipping build targets, optional features, release builds** —
  [BUILDING.md](BUILDING.md#build-targets).
- **macOS signing and packaging** (`scripts/sign_macos.sh`,
  `scripts/package_macos.sh`, and the `sign_macos` / `package_macos` targets) —
  [BUILDING.md](BUILDING.md#signing-and-notarization-macos).
- **`scripts/upload-sentry-symbols.sh`** — uploads debug symbols for
  symbolicated crash reports; see the usage block at the top of the script and
  the debug-symbols section of [BUILDING.md](BUILDING.md#release-builds-and-debug-symbols).
- **Skins and tile sheets** — [SKINS.md](SKINS.md), and
  [SKINS_3D.md](SKINS_3D.md) for the 3D view.
- **Replay logging and the `.wbv` format** — [logging.md](logging.md).
