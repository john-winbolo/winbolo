#!/usr/bin/env bash
# Tier bench queue (8v8 and 4v4) for Linux, macOS or Git Bash.
#   ./run_bench.sh <slots> <machine 1..4> [more run_bench.py options]
#   e.g. ./run_bench.sh 2 1
# Ctrl-C once: the runner sends "quit" to its games and waits for them.
set -eu
if [ $# -lt 2 ]; then
  echo "usage: $0 <slots> <machine 1..4> [options]" >&2
  exit 2
fi
SLOTS=$1; MACHINE=$2; shift 2
HERE=$(cd "$(dirname "$0")" && pwd)
PY=python3
command -v python3 >/dev/null 2>&1 || PY=python
exec "$PY" "$HERE/run_bench.py" --slots "$SLOTS" --machine "$MACHINE" --of "${OF:-4}" "$@"
