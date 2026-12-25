#!/usr/bin/env bash
# Compiles the engine for the website. Needs WASI SDK 35: https://github.com/WebAssembly/wasi-sdk/releases/tag/wasi-sdk-35
set -euo pipefail
cd "$(dirname "$0")/.."
: "${WASI_SDK:?Set WASI_SDK to the folder where you unpacked it}"
"$WASI_SDK/bin/clang++" --target=wasm32-wasip1 -mexec-model=reactor -std=c++17 -Oz -fvisibility=hidden \
  -fwasm-exceptions -mllvm -wasm-use-legacy-eh=false -lunwind \
  web/web.cpp src/bplus_tree.cpp src/pager.cpp src/log.cpp src/page.cpp src/disk.cpp \
  -Wl,--strip-all,--gc-sections,--export=allocate,--export=release,--export=load,--export=find,--export=save,--export=drop,--export=layout,--export=pull_the_plug \
  -Wl,-z,stack-size=262144 -o site/engine.wasm
ls -l site/engine.wasm
