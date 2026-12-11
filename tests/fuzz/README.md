# Packet-parser fuzzing (hardening plan §1.2)

Both sides of the wire hand-parse binary with manual bounds checks. With
open-source self-compilable clients, hostile packets are a certainty, and one
missed bound is a remote crash on the dedicated server. These fuzz targets feed
attacker-controlled bytes straight into the parsers, exactly as a hostile
datagram arrives; AddressSanitizer turns any out-of-bounds read into a hard
abort with the triggering input.

## Platform: Linux + Clang

The targets build with **Clang** and `-fsanitize=fuzzer,address` on Linux. The
pure C parsers compile fine there and the normal MSVC/GCC builds are untouched —
`WB_FUZZ` is OFF by default and gates the targets, the corpus ctests, and the
`transport_udp_server.c` dispatcher seam out of every shipping build.

**AFL++ fallback:** if requiring Clang/libFuzzer is unwanted, the same target
functions (`LLVMFuzzerTestOneInput`) compile under `afl-clang-fast` with an
AFL persistent-mode shim; the seed corpus below transfers unchanged. libFuzzer
is the default because it needs no external driver.

## Targets

| Target | Surface |
|---|---|
| `fuzz_wire_codec` (tier 1) | The bounded generated `unpack*` codecs + `commandCodecDecode` — the single bounds-checked path Cluster A codegen produced. Pure, no context. Doubles as the architecture plan's A.5 differential guard. |
| `fuzz_channel_frame` (tier 1) | `channelRecvFrame` — the one variable-length frame parser the channel-mux rework collapsed every reliable queue, the `CONTROL_TICK`/`_ACK` carrier, and the three bulk chunkers onto. Every reliable byte the transport receives now passes through it. Pure, no context; reinitialises a `ChannelMux` per input and drains every channel afterward to exercise in-order delivery + stream reassembly, not just the parse. |
| `fuzz_voice_segment` (tier 1) | `voiceSegmentUnpackUp` / `voiceSegmentUnpackDown` — the parse sites for everything carried on `CHANNEL_VOICE`. Voice is best-effort, so a segment arrives with nothing upstream vouching for it, and each parse hands back an opus pointer into the caller's buffer plus a length that is passed straight on. Pure, no context; every accepted payload is summed into a volatile sink so ASan sees an over-long `opusLen` rather than a silent walk off the end. |
| `fuzz_tutorial_tokens` (tier 1) | `tutorialTokensSplit` / `tutorialTokensExpand` — the key tokens (`{ACCEL}`, `{FIRE}` ...) in a scenario's popup, status line and announcement. That text comes from whatever server the player joined, and every client splits it and writes the tokens out as key names into fixed buffers. Input is `[u8 cap][u8 max][text]`; the text is copied onto an exact-size heap buffer. Each input runs the split and three expands (no names, one-byte names, long names) and aborts if the pieces do not join back into the text or the expand leaves its buffer, misses its NUL or misreports its length. |
| `fuzz_bulk_transfer` (tier 1) | The bulk-transfer receive state machine (`bulkParseStreamHeader` + `bulkReceiverFeed`) that reassembles map download / resync / upload / preview blobs off `CHANNEL_BULK`. The stream header (`kind`/`gen`/`totalSize`/`pathLen`/`path`) and body length are wire-supplied and untrusted. The harness feeds the input in split fragments through a bounding sink that allocates `dst` to exactly `totalSize`, so ASan catches any body-fill write past the buffer. |
| `fuzz_server_dispatch` (tier 2) | The full `serverProcessPacket` switch and the hand-written count-loops / chunk reassembly codegen did **not** touch (COMMAND_TICK, MAP_ACK, the reliable event loops, lobby/map handlers) — the highest remaining over-read surface. Runs socket-free and thread-free via the `WB_FUZZ`-gated seam. |
| `fuzz_client_snapshot` | The client `PACKET_STATE_SNAPSHOT` decoder — specifically the count-driven reliable-event loop and its `unpackGameEvent` call (the suspected over-read at `transport_udp_client.c:~1550`). Input is the snapshot body; the seam frames a header and feeds it on an exact-size, ASan-guarded buffer. |
| `fuzz_join_accept` | The client `PACKET_JOIN_ACCEPT` handler — the join handshake (server-assigned slot, mapSize/connId parsing), a path the snapshot target can't reach (it starts already CONNECTED). Input is the accept body. |
| `fuzz_map_load` | `mapLoadCompressedMap` — the parser every map that arrives over the network lands in: one zlib stream that inflates into the bases, pillboxes and starts structs and then the 256x256 terrain array. Input is the whole compressed blob, copied onto an exact-size heap buffer so ASan catches an over-read past `inputLen`. Covers the reject paths around zlib; it almost never reaches a successful load, because a mutated stream rarely passes zlib's checksum. |
| `fuzz_map_fields` | The same loader, past the zlib gate. Takes the struct region straight from the fuzzer, fills the terrain from the rest of the input, compresses the two with zlib as the writer does, and hands the result to the real `mapLoadCompressedMap`, so every input loads. This is what exercises `basesValidate` / `pillsValidate` / `startsValidate` and the terrain values the nibble-packed file format cannot express. Each input costs a full compress and decompress, so it runs far slower than `fuzz_map_load` and saturates within seconds. |
| `fuzz_replay` | The log viewer loading and playing a `.wbv` — a file anyone can hand it, including the round a game server sends for the post-game reel. Input is `[u16 big-endian scriptsLen][scripts.json][log.dat]`, with `scriptsLen` clamped to what follows and 0 leaving the member out. The target stores both in a zip built in memory and hands it to `lv_screenLoadMapFromMemory`, so every input runs the viewer's zip reading, the `scripts.json` parser and the load walks (total time, game start, slot names, rule changes, presentation index, server ticks) on a plaintext log the fuzzer can mutate. It then plays at most 4096 ticks, seeks back to halfway through what it played and then to the start, and reads the server-tick lookup, the scripts holder, the rule changes and the slot names into a volatile sink. Nothing touches the disk. |
| `fuzz_gltf_read` | `scene3dGltfRead` — the 3D view's reader for the `.glb` files a skin replaces a built-in model with, which come from Steam Workshop. It walks the GLB container, parses the JSON chunk with cJSON and follows every accessor, buffer view and node it names into the BIN chunk. Input is the whole file, copied onto an exact-size heap buffer. A mesh it reads must be whole triangles with every index in range, every number finite and every count within the reader's limits, and a refusal must leave the mesh empty with a reason; anything else aborts. Each mesh read then goes through the size check against the tank. Each input is also read for its texture (`scene3dGltfReadImage`), which follows the materials' textures to the image in the BIN chunk, walks its PNG chunks, inflates its pixels and decodes it with stb_image: texture coordinates must be none or 0 and up within the limit, an image within the size limits with every byte of it read, and a refusal must leave the mesh and the image empty. Each input is read a third time with its maps (`scene3dGltfReadMaps`), which follows the materials' `normalTexture` and `metallicRoughnessTexture` to two more images in the BIN chunk and decodes them: each map must be the image's width and height with every byte of it read, or there is none, and a refusal must leave the mesh, the image and the maps empty. Last, each input is read as an image file on its own (`scene3dGltfDecodeImage`), as a skin's ground images are: an image within the size limits with every byte read, or a refusal with a reason and nothing kept. Pure, no context. |
| `fuzz_summary` | `wbvsummary` describing a `.wbv` (`lvSummaryRun`, `src/logviewer/lv_summary.c`): WinBolo.net runs it on every recording a game server uploads. The same input as `fuzz_replay`, and seeded from `corpus/replay/`. The target builds the zip in memory, then runs the zip checks, the decode to the end and both JSON documents with tracks on and a cap of 64 listed events, so the cut runs too. Two more kinds of input, told apart by how a section starts and seeded from `corpus/summary/`: a first section starting `WBAT` is stored as `attribution.trk` in place of `scripts.json`, so the track parser and the code that gives each track record to a player run; and a second section starting `BMAPBOLO` is a map file, given to `lvSummaryMapFile` (the tool's `--map`). A result outside the `LV_SUMMARY_*` codes, or a document not NUL-terminated at its length, aborts. It also builds on its own, under AddressSanitizer and UndefinedBehaviorSanitizer, from the tool's standalone project: `CC=clang cmake -B build-fuzz-summary -S src/tools/wbvsummary -DWBVSUMMARY_FUZZ=ON`. |

## Build

```sh
cmake -B build-fuzz -DWB_FUZZ=ON \
      -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
# Build just the fuzz targets (pulls only their library deps, not the whole game):
cmake --build build-fuzz --target fuzz_wire_codec fuzz_channel_frame fuzz_voice_segment fuzz_bulk_transfer fuzz_server_dispatch fuzz_client_snapshot fuzz_join_accept fuzz_map_load fuzz_map_fields fuzz_replay fuzz_summary fuzz_tutorial_tokens fuzz_gltf_read
```

`WB_FUZZ` is a **dedicated build config** — when ON the whole build is
instrumented with ASan + coverage. Keep it in its own build dir.

## Two run modes

**1. Corpus replay — the per-commit net (ctest).** Each target is run over its
committed corpus + crash set with `-runs=0` (load and execute each input once,
no mutation): bounded, deterministic, pass/fail. This is the permanent safety
net — "no known-hostile packet crashes the parser."

```sh
ctest --test-dir build-fuzz -R '^fuzz\.'
```

**2. Discovery — time-boxed exploration (NOT a ctest).** Let the engine explore
with a budget; a crash is minimized and dropped into `crashes/`, where mode 1
then guards it forever.

```sh
tests/fuzz/run_discovery.sh wire_codec 300 build-fuzz
tests/fuzz/run_discovery.sh server_dispatch 300 build-fuzz
```

The fuzz build strips the app's own logging (`WINBOLO_LOG_LEVEL=OFF` plus the
`WB_FUZZ`-gated hot-path `fprintf`s), so the only output is libFuzzer's — the
log stays small over a multi-hour run and still reports the total executions.
`run_discovery.sh` passes `-print_final_stats=1`; the count is on the
`stat::number_of_executed_units:` line, and libFuzzer also prints periodic
`#<n> ... exec/s` pulses and a closing `Done <n> runs`.

### If a target crawls at single-digit exec/s

The sanitizer symbolizes each newly covered function by starting
`llvm-symbolizer`. Where only a versioned `llvm-symbolizer-N` is on PATH that
start fails, the reply pipe never reaches EOF, and the run stalls about 90
seconds per attempt — `Done 22 runs in 90 second(s)` at 0% CPU, with the main
thread in `pipe_read`. It hits the targets linking the most code hardest.

`run_discovery.sh` detects this and sets `ASAN_OPTIONS=symbolize=0`. macOS is
not affected, since its runtime falls back to `atos`, so the guard leaves it
alone. Setting `ASAN_SYMBOLIZER_PATH` does *not* help, and neither does
libFuzzer's `-symbolize=0`. Replaying an artifact symbolizes fine, so leave
the variable unset when you replay one and you still get named frames.

### Long unattended runs (parallel)

`run_discovery.sh` is single-process. For an overnight run, drive the binary
directly with `-jobs`/`-workers` so every core fuzzes; each worker writes a
`fuzz-<id>.log`, and the total executions is the sum of their final stats:

```sh
mkdir -p ~/fuzz-build/fuzz-corpus-client_snapshot
( cd ~/fuzz-build && nohup ./fuzz_client_snapshot \
    -max_total_time=21600 -jobs=$(nproc) -workers=$(nproc) -print_final_stats=1 \
    -artifact_prefix=<repo>/tests/fuzz/crashes/ \
    fuzz-corpus-client_snapshot <repo>/tests/fuzz/corpus/client_snapshot \
    >/dev/null 2>&1 & )

# In the morning: total executions across workers, and any new crashes
awk '/number_of_executed_units/{s+=$2} END{print s" total execs"}' ~/fuzz-build/fuzz-*.log
ls <repo>/tests/fuzz/crashes/
```

## Corpus

- `corpus/wire_codec/` — seeded from the committed wire fixtures
  (`tests/fixtures/wire/*.hex`, real session bytes captured by Cluster A's
  `WIRE_CORPUS_TAP`). Regenerate with `tests/fuzz/seed_from_fixtures.sh`.
- `corpus/channel_frame/` — hand-authored well-formed channel frames covering
  the codec's shapes: the empty "go quiet" frame, an ack-only frame, a single
  in-order game segment, a combined ack-list + multi-channel segment-list frame,
  a bulk stream segment (drives reassembly), and an out-of-order segment the
  reorder buffer must hold. All are non-crashing so the replay ctest stays green;
  discovery mutates from them into truncated / oversized / bad-id frames.
- `corpus/voice_segment/` — hand-authored well-formed voice segments in both
  directions: the shortest client→server segment that carries audio, a typical
  one, one with the end-of-utterance flag set, and server→client segments from
  the first and last tank slot. Each direction also gets a maximum-length
  payload (`VOICE_SEG_MAX_OPUS`), the seed nearest an over-read. All are
  non-crashing so the replay ctest stays green; discovery mutates them into
  header-only, oversized and out-of-range-`fromPlayer` segments.
- `corpus/bulk_transfer/` — hand-authored well-formed bulk streams (header +
  body): a small download, an upload, a preview carrying a path, a resync, two
  back-to-back transfers (tail of one + head of the next), and a header that
  announces more body than it provides (stays mid-body). All non-crashing so
  the replay ctest stays green; discovery mutates them into truncated headers,
  oversized `totalSize`, and bad `pathLen` values.
- `corpus/server_dispatch/` — hand-seeded minimal datagrams with valid
  `'W''B'`-magic headers (ping, join, map-ack, quit, command-tick, input).
  The seam's `LLVMFuzzerInitialize` drives one real cookie-gated JOIN to
  completion (`fuzzServerWarmJoin`), so the dispatcher starts with a client
  connected at the seam's fixed peer address. Without this the post-JOIN
  handlers — COMMAND_TICK, INPUT, CONTROL_ACK, the reliable event loops and
  map reassembly, i.e. the hand-written count-loops this target exists to
  reach — all bail at their `serverFindClient() < 0` guard, leaving coverage
  pinned near the JOIN gate. To enrich these seeds with real post-JOIN traffic,
  capture the client→server datagrams a loopback session produces and drop them
  here as whole datagrams (the seam replays one datagram per input).
- `corpus/map_load/` — the real Everard Island blob (the first `E_MAP_LEN`
  bytes of `E_MAP` in `everard_map.h`), a zlib stream holding the struct
  region and no terrain, one holding a byte less than the struct region, and
  a blob with all three counts at their maxima over all-`DEEP_SEA` terrain.
  Everard and the maxima blob load; the other two pin the reject paths.
- `corpus/map_fields/` — struct-region-plus-terrain inputs for the compressing
  target: a plain map with no objects and uniform terrain, one with all three
  counts at their maxima and every base field set to 200 (past the owner and
  stock clamps) over terrain of 200, and a terrain mix spanning legal tiles,
  `DEEP_SEA` (255) and nothing in between. All load, by construction.
- `corpus/replay/` — every committed recording in `tests/fixtures/wbv/`, plus
  a scripted round (`scripts.json` and panel, score and announcement records)
  that the `lv_presentation_scripted_round` unit case keeps when `WB_KEEP_WBV`
  names a path. Regenerate with `tests/fuzz/seed_replay.sh <build-dir>`, where
  the build dir holds `WinBoloUnitTests`.
- `corpus/gltf_read/` — seven of the smallest files `Scene3dExport --all`
  writes (a tree's top, a tree, a beam, a splash, a puff, a flame and the
  aerial's top piece with its pennant: between them the leaves, unlit, foam,
  facing, glow and flag parts, see-through parts and team shades), and
  `blender_hierarchy.bin`, a file laid out as Blender lays one out: a node
  hierarchy with a translation, rotation and scale and a matrix, positions
  and normals interleaved in one buffer view with a stride, 16 bit colours,
  texture coordinates, 16 and 8 bit indices and `.001` material names, and
  `textured_quad.bin`, a quad with texture coordinates past 1 and a 4x4 PNG
  as its texture, written by `scene3dGltfWriteImage`, and
  `textured_maps.bin`, the same kind of quad with a 4x4 image, normal map
  and finish map and a normal scale of 1.5, written by
  `scene3dGltfWriteMaps`, and `maps_no_base.bin`, that file with every
  material's `baseColorTexture` taken out, so its maps are checked and not
  read. All read. Each is a
  `.glb` named `.bin`, as every seed is. Regenerate the first seven with
  `Scene3dExport --all <dir>` and copy them from `<dir>/3d-all/<name>.glb`
  and `<dir>/3d/<name>.glb`. Besides those, `ground_image_png.bin` and
  `ground_image_jpg.bin` are a 16x16 PNG and JPEG on their own, as a skin's
  ground image is, for the read of an image file by itself.
- `corpus/summary/` — the `fuzz_summary` inputs `corpus/replay/` cannot hold:
  each committed recording that has an `attribution.trk` and is no more than
  64 KB, as `[u16 length][attribution.trk][log.dat]`, and each map under
  `tests/baseline/maps/`, as two zero bytes and the map file. Regenerate with
  `tests/fuzz/seed_summary.sh`.
- `crashes/` — minimized regressions. A crash found in discovery lands here and
  is replayed by the ctest on every build. Commit new crash inputs alongside
  the fix. The `fuzz_replay` inputs here are the exception: they were not
  minimized, and keep the `crash-` and `timeout-` names libFuzzer wrote them
  under.

## Known lead this harness is built to catch

`transport_udp_client.c:~1550` guards the reliable-event loop with
`if (pos + 1 > len) break;` (one byte) but then calls `unpackGameEvent`, which
`memcpy`s up to `gameEventDataSize(type)` bytes (`GAME_EVENT_MAX_DATA` = 8 for
unknown types) with no `avail` bound — a truncated final event over-reads the
datagram. `fuzz_client_snapshot` exists to reach exactly this loop; discovery
should find the truncated-event input that trips it. When it does, drop the
minimized artifact into `crashes/` so the replay ctest guards the fix.
