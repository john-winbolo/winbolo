#!/usr/bin/env bash
# Build the fuzz_summary seeds that fuzz_replay's corpus cannot give it.
#
# fuzz_summary reads fuzz_replay's input, [u16 big-endian len][first section]
# [second section], and takes two more kinds of it (tests/fuzz/fuzz_summary.c):
#
#   - a first section starting "WBAT" is the recording's attribution.trk and
#     the second its log.dat. Each tests/fixtures/wbv/*.wbv that holds a track
#     and is no more than 64 KB as a seed becomes
#     corpus/summary/<name>.track.bin;
#   - a second section starting "BMAPBOLO" is a map file for the tool's --map.
#     Each tests/baseline/maps/*.map becomes corpus/summary/<name>.map.bin.
#
# Usage:
#   tests/fuzz/seed_summary.sh
#
# Idempotent: re-run it after the fixtures or the maps change, then commit
# tests/fuzz/corpus/summary/.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
out="$here/corpus/summary"

mkdir -p "$out"
python3 - "$repo/tests/fixtures/wbv" "$repo/tests/baseline/maps" "$out" <<'EOF'
import glob
import os
import struct
import sys
import zipfile

fixtures, maps, out = sys.argv[1], sys.argv[2], sys.argv[3]
# The largest seed written. fuzz_summary takes up to 1 MB, but a seed near
# that slows every run of the fuzzer and adds its size to the repository; a
# long recording teaches it nothing the short ones do not.
MAX_INPUT = 64 * 1024

def name_of(path, ext):
    return os.path.basename(path)[:-len(ext)].lower().replace(" ", "_")

for src in sorted(glob.glob(os.path.join(fixtures, "*.wbv"))):
    with zipfile.ZipFile(src) as z:
        if "attribution.trk" not in z.namelist():
            continue
        log = z.read("log.dat")
        track = z.read("attribution.trk")
    if len(track) > 0xFFFF or 2 + len(track) + len(log) > MAX_INPUT:
        print("skipped %s: too large for a seed" % os.path.basename(src))
        continue
    if not track.startswith(b"WBAT"):
        sys.exit("%s: attribution.trk does not start WBAT" % src)
    dst = os.path.join(out, name_of(src, ".wbv") + ".track.bin")
    with open(dst, "wb") as f:
        f.write(struct.pack(">H", len(track)) + track + log)

for src in sorted(glob.glob(os.path.join(maps, "*.map"))):
    with open(src, "rb") as f:
        data = f.read()
    if not data.startswith(b"BMAPBOLO"):
        sys.exit("%s: not a BMAPBOLO file" % src)
    dst = os.path.join(out, name_of(src, ".map") + ".map.bin")
    with open(dst, "wb") as f:
        f.write(struct.pack(">H", 0) + data)
EOF

echo "wrote seeds to $out"
