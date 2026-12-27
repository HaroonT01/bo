#!/bin/bash
# Starts a real WaW executable under Wine from a staging directory so ~/waw_game_files is untouched.
#   tests/real.sh CoDWaW.exe [seconds]
#   WAW_CLIENT_LAUNCH=1 WAW_CLIENT_SELFTEST=1 tests/real.sh CoDWaWmp.exe 30
set -uo pipefail
cd "$(dirname "$0")/.."
GAME=${GAME:-$HOME/waw_game_files} EXE=$1 SECONDS_MAX=${2:-60}
shift 2 2>/dev/null || true
. "$HOME/waw/scripts/rounds/wine_env.sh"
export WINEDLLOVERRIDES="$WINEDLLOVERRIDES;xinput1_3=n,b" WINEPREFIX=$PWD/build/prefix GUARD_MEM=5000
if [ ! -f "$WINEPREFIX/system.reg" ]; then
  new_prefix "$WINEPREFIX"
  guarded build/wineboot.json 180 "$WINE" wineboot --init >/dev/null 2>&1
fi
export WINEDEBUG=${TRACE:--all}
dir=$PWD/build/real-${EXE%.exe}
rm -rf "$dir"; mkdir -p "$dir"
cp "$GAME/$EXE" "$GAME"/binkw32.dll "$GAME"/localization.txt "$dir/"
for bmp in cod.bmp codlogo.bmp; do [ -f "$GAME/$bmp" ] && cp "$GAME/$bmp" "$dir/"; done
for link in main zone redist; do [ -e "$GAME/$link" ] && ln -s "$GAME/$link" "$dir/$link"; done
cd "$dir"
if [ -n "${WAW_CLIENT_LAUNCH:-}" ]; then
  cp "$OLDPWD/build/waw-client.exe" "$OLDPWD/build/waw-client.dll" "$dir/"
  export WINEDLLOVERRIDES="${WINEDLLOVERRIDES//;xinput1_3=n,b/}"
  MODE_FLAG="-mp"; [ "$EXE" = "CoDWaW.exe" ] && MODE_FLAG="-sp"
  guarded report.json "$SECONDS_MAX" bash -c '
    w="$1"; mf="$2"; shift 2
    "$w" ./waw-client.exe "$mf" "$@" > out.txt 2>&1 & pid=$!
    for i in $(seq 1 12); do sleep 1; kill -0 $pid 2>/dev/null || break
      xwininfo -root -tree 2>/dev/null | grep -E "\"[^\"]+\"" > windows.txt; done
    wait $pid' _ "$WINE" "$MODE_FLAG" "$@" > guard.txt 2>&1
else
  cp "$OLDPWD/build/XINPUT1_3.dll" "$dir/"
  guarded report.json "$SECONDS_MAX" bash -c '
    w="$1"; exe="$2"; shift 2
    "$w" "./$exe" "$@" > out.txt 2>&1 & pid=$!
    for i in $(seq 1 12); do sleep 1; kill -0 $pid 2>/dev/null || break
      xwininfo -root -tree 2>/dev/null | grep -E "\"[^\"]+\"" > windows.txt; done
    wait $pid' _ "$WINE" "$EXE" "$@" > guard.txt 2>&1
fi
python3 -c 'import json; d=json.load(open("report.json")); print({k:d[k] for k in ("exit_code","terminated_by_guard","elapsed_s","peak_tagged_mem_mb")})'
echo "--- client log"; cat waw-client.log 2>/dev/null || echo "(none: the library was not loaded)"
[ -n "${WAW_CLIENT_SELFTEST:-}" ] && exit "$(python3 -c 'import json; print(0 if json.load(open("report.json"))["exit_code"] == 43 else 1)')"
echo "--- windows"; cat windows.txt 2>/dev/null
echo "--- wine"; tail -40 out.txt
echo "--- files made"; find . -newer "$EXE" -type f | head -20
