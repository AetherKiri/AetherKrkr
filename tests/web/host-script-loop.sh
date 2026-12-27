#!/usr/bin/env bash
set -eu
root="$(cd "$(dirname "$0")/../.." && pwd)"
work="$(mktemp -d)"
trap 'rm -r "$work"' EXIT
cd "$work"
flags=(-std=c++17 -O2 -pthread -fwasm-exceptions -sWASM_LEGACY_EXCEPTIONS=1 -sSUPPORT_LONGJMP=wasm)
test_source="$root/tests/web/host-script-loop.cpp"
em++ "${flags[@]}" -I"$root/core/environ" -DSCRIPT_LOOP_SIDE_MODULE -fPIC -sSIDE_MODULE=1 "$test_source" "$root/core/environ/HostScriptLoop.cpp" -o side.wasm
em++ "${flags[@]}" -sMAIN_MODULE=2 -sPTHREAD_POOL_SIZE=2 -sINITIAL_MEMORY=67108864 "$test_source" side.wasm -o mainweb.js
node mainweb.js
