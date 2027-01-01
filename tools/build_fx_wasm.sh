#!/bin/sh
# The lighting engine (firmware/src/fx.c) as WebAssembly for the keytrace app: the same code as on the keyboard,
# so the preview in the app is what the keys will show. Needs zig (brew install zig).
set -e
cd "$(dirname "$0")/.."
zig cc -target wasm32-freestanding -O2 -nostdlib -DFX_WASM -Ifirmware/src \
    -Wl,--no-entry -Wl,--export-memory -o app/fx.wasm firmware/src/fx.c firmware/src/keymap_fun68.c
ls -l app/fx.wasm
