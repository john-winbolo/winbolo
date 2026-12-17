# Unit tests: renderer files linked into the test binary

The `tests/unit/` include-rule exception is in
[include-rules.md](include-rules.md). This file is the second,
narrower rule that rides on the same target.

## Linked GUI sources

**Linked GUI sources.** A second, narrower exception rides on the
same target, and it is not a T2 grant. Twenty-seven `src/gui/sdl3` files
are compiled *into* `WinBoloUnitTests`, the only files from a
renderer directory that are, with the one ImGui file named below:
`skin_source.c`, `tileloader.c`, `sdl_bmp.c`, `sound_variants.c`,
`sound_mix.c`, `overview_camera.cpp`, `overview_fog.cpp`,
`overview_hud_layout.cpp`, `sprite_positions.c`, `ring_band.c`,
`map_colours.c`, `map_markers.c`, `map_terrain.c`, `mapview.c`,
`dialogs/dialog_quit.cpp`,
`workshop_sync.c`, `input_source.c`, `news_image_budget.cpp`,
`dialogs/clip_gif_core.c`,
`newswire_slide.c`, `sim_rules_phrase.c`, `tutorial_tokens.c`,
`gfx_settings.c`, `gfx_prefs.c`, `tank_label.c` and
`tank_label_live.c`.
Between them they hold skin lookup, the tile sheet
builder, the BMP sheet reader, the sound variant naming, the
effects mixer's step that scales one slot's samples by its left and
right gains into the mix accumulator, the map
overview's camera maths, its fog mask, its in-window HUD geometry
and the sprite placement arithmetic behind `mapview.c`'s drawers.
`newswire_slide.c` is when a newswire that hides itself is on screen:
arithmetic on the times it is given, with no clock and no SDL.
`ring_band.c` is here for `ringAnimAt`, which is where a closing ring
is and how solid after a given elapsed time — pure arithmetic, no
renderer, and the one piece of the smart ping's arrival effect and
the overview's respawn ring that a test can observe at all.
`map_colours.c` is the colours a map square and its markers get when
they are drawn too small for their sprites, with a skin's
`[MapPalette]` entries over the built-in ones, and `map_markers.c`
is the marker shapes themselves (the tank triangle, the pill disc and
the base square), drawn with an `SDL_Renderer *` they are handed, as
`sdl_bmp.c`'s upload calls are; `tests/unit/test_map_colours.c` and
`test_map_markers.c` drive them.
`map_terrain.c` is the ground of a map view, square by square: the
tile from the sheet with a mine over it, or one flat colour a square
with the pillbox and base markers over the ground. What is on each
square comes from a callback the view passes, and it draws with the
`SDL_Renderer *` it is handed; `tests/unit/test_map_terrain.c` draws
it into a software renderer on a surface. `mapview.c` is the classic
view's drawers for the ground, shells, tanks and builders, and the
menu background's view of a `ServerSim`. It has no window, renderer
or device of its own either: it is handed its renderer, as
`map_markers.c` is.
`sim_rules_phrase.c` is the words a player reads beside a sim rule's
value, built from lang table strings; `tests/unit/test_sim_rules_desc.c`
and `test_sim_rules_describe.c` drive it.
`dialogs/dialog_quit.cpp` is the odd one by directory and not by
rule: it is one of the files under `dialogs/` that hold no ImGui
(`dialogs/clip_gif_core.c` is another
on this list), and it is there so that
`dialogQuitClassify` — what a quit means to
whichever dialog is up — can be driven from a test with hand-built
events instead of a window (see [Standalone ImGui dialogs](frontends.md#standalone-imgui-dialogs--controller-navigation-and-quit)).
`workshop_sync.c` holds the Workshop sync, which copies subscribed
items into the Workshop directory: directory reads, file copies and
a JSON index, with no ImGui and no renderer. In the test the Steam
calls are replaced by a source table and the stub wrapper links the
rest; `tests/unit/test_workshop_sync.c` drives it.
`input_source.c` tracks which device the player last used and whether
controller driving should add auto-slowdown; it reads SDL events it is
handed and two gamepad queries, which `tests/unit/test_stubs.c`
answers from test-controllable flags, and
`tests/unit/test_input_source.c` drives it.
`tutorial_tokens.c` is the key tokens a tutorial text or a scenario's
popup, status line or announcement may carry (`{ACCEL}`, `{QUICK_TREE}`
and the rest): finding them in a text, splitting a text round them and
writing them out as names. It includes `input.h` for the key bindings
and nothing from the renderer; `tests/unit/test_scenario_popup.c`,
`test_tutorial_tokens_parse.c` and `test_tutorial_text_check.c` drive
it, and the fuzz target `fuzz_tutorial_tokens` compiles it too.
`news_image_budget.cpp` is the news image cache's eviction rule: how
many bytes of decoded images it keeps and which of them it may drop,
worked out from URLs, byte counts and frame numbers. The cache itself,
which downloads with libcurl and creates the textures, stays out;
`tests/unit/test_news_image_budget.cpp` drives the rule.
`dialogs/clip_gif_core.c` holds the recap clip GIF's length rules
(whole 100 ms frames between 1 s and 30 s, held to the replay time
left, and the seek bar position maths), the crop choice (the player's
frame or the centre of the view), the Preview clip state (where the
clip starts and ends, and when the preview ends or lets go), the
gallery's metadata JSON file with its fill, write, read and
newest-first folder scan, and the UTF-8 safe text fill. It is plain C
over SDL and cJSON, with no ImGui and no renderer, and
`tests/unit/test_clip_gif_core.c` drives it. The game's replay
(`dialogs/lobby/lobby_clip_gif.cpp`) and the Log Viewer
(`src/logviewer/imgui/imgui_clip_gif.cpp`) make their GIFs with one
shared ImGui file, `dialogs/clip_gif_capture.cpp`: the preview
playback, the capture loop, the progress window and where the GIF goes
on each platform. Each host gives it its replay as a table of calls
(`ClipGifReplay`), so the shared file needs nothing of the lobby or of
the viewer. A frame is not read straight off the viewer's render
target, which is pixel art at a whole number of target pixels an art
pixel (`lv_windowGetZoomFactor`; the host gives it as `texelScale`, and
the crop is in pixels of the map at 1x): `dialogs/clip_gif_frame.h` draws the
crop into a texture of its own at the scale the screen shows it
(`clipGifFrameScale`, the zoom times the pixel density, held between 1
and 2), asks the host to draw the tank names over it as its screen
does (`lv_drawTankLabelsOver`, which the viewer's own blit and the
reel's `lvEmbedDrawTankLabels` share), and reads that back, so a GIF
shows the names at the size they appear rather than a 10 px face
blown up with the tiles. The gallery's preview plays a GIF the way a
browser does: `stbiGifStreamOpen` in `src/third_party/stb` reads one
frame at a time as each is shown and rewinds at the end, so the
preview holds the file's bytes and five frames' worth of pixels
however long the clip is, rather than every decoded frame at once.
`gfx_prefs.c` reads the saved skin id and Tile Detail out of the
preferences document for the game and the standalone Log Viewer, and
saves and reads where the loaded skin's files are, which is how the
viewer opens a Steam Workshop skin with no Steam connection; it calls
the preferences reader, `gfx_settings.c` and `skin_source.c` and no
SDL, and `tests/unit/test_gfx_prefs.c` drives it.
`tank_label.c` is a tank's name on the map, with its flag or bot chip
and its voice glyph, drawn with the `SDL_Renderer` and TTF face it is
handed from the label text and a `TankLabelFacts` the caller fills; it
asks nothing about the player itself. `tank_label_live.c` is
`tankLabelFactsLive`, which fills those facts from the game's own
players through `sdl3imgui.h` and `voice.h` accessors; the game clients
compile it and the Log Viewer does not, since its game view fills the
facts from the recording. `tests/unit/test_tank_label.c` compiles both
into itself with `WINBOLO_VOICE` defined, as the game clients build
them, answers their accessors and pictures with stubs, and draws labels
into a software renderer on a surface; the test binary links SDL3_ttf
for it.
All twenty-seven are each called directly by a test beside them;
`gfx_settings.c` is also here because `tileloader.c` calls it, and
`test_fog_roads.c` drives it on its own.

They do not borrow the target's T2 access. They keep the `gui`
profile's public-only rule. That is the rule which qualifies a file
for this list: **a leaf a test can call with no display attached — no
ImGui, and no window, renderer or audio device of its own.** Nothing
here creates or holds one. One file outside the twenty-seven is the single
named exception to the "no ImGui" part; see the paragraph after this
one. `sdl_bmp.c` marks where the boundary runs: its upload calls take
an `SDL_Renderer *` they are handed, and the surface-level half the
tests use needs none, so the file goes in while a file that opened a
renderer would not. The drawing half of the overview
(`overview_view.cpp`) does not qualify and stays out.

`dialogs/imgui_nav_outline.cpp` is that exception: it is the one
source linked into `WinBoloUnitTests` that uses ImGui, and for it the
test binary also links `imgui_backends`. It is the focus outline and
its key rule: which key press only shows the outline and which press
acts, read from and written to ImGui's own nav state and key owners.
That rule cannot be tested without ImGui, because ImGui is what it
acts on. `tests/unit/test_nav_outline.cpp` drives it in a headless
ImGui context: the test creates a context, feeds it key and mouse
events, and runs `NewFrame` and `Render` with no window, no renderer
and no platform or renderer backend running. So the file still meets
the aim of the rule, no display attached, and only the "no ImGui" part
is set aside, for this file alone. A second ImGui file joins only on
the same terms: it opens no window, renderer or device, and its test
runs ImGui with no display.

The alternative, for the geometry files, was moving the maths into
`src/bolo/`, which would put pixel, zoom and panel-layout concerns
onto the sim purely to buy testability. Keeping them in the renderer
and linking the leaf files is the smaller distortion of the two.

**Rests on** each of the twenty-seven still meeting that rule, so it is
checked per file rather than for the group. One that gains an ImGui
include, or that opens a renderer or a device of its own, has left the
category, and the answer is to split the leaf back out — the link
break is the signal, not a build problem to route around by widening
the test binary. Another file joins only on the same test: callable
with no display attached, or it does not go in.

Six `src/mapeditor` files ride the same rule from a different
directory and are not on that list: `mapeditor_scenario.c`,
`mapeditor_scenario_form.c`, `mapeditor_scenario_check.c`,
`mapeditor_scenario_pack.c`, `mapeditor_scenario_fndesc.c` and
`mapeditor_scenario_fnscan.c`. Between them they hold the scenario
panel's non-drawing half: the script file beside a map, the manifest
behind the metadata, lobby, rules, tags and trigger forms, the check
over the pane's text, the container the editor writes, the description
and stub text shown beside each function, and the scan for which
functions a script has already written. Each is plain C that draws
nothing and opens no window, renderer or device, so each meets the
same test the files listed above do. `mapeditor_scenario_check.c` is the one of
the six that reaches the scenario library's Lua-facing side:
`scenarioValidateSource` loads the pane's text in a Lua state of its
own, which none of the other five do. `mapeditor_scenario_fndesc.c`
reads the same function catalogue through `scenarioLuaFunctions`, but
reads it out of a table and opens no state.
