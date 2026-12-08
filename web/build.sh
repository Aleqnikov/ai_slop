#!/usr/bin/env bash
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
build_root=${VFY_WEB_BUILD_DIR:-"$root/build-web"}
cmake_bin=${CMAKE_BIN:-cmake}
jobs=${VFY_WEB_JOBS:-2}
z3_revision=54d30f26f72ce62f5dcb5a5258f632f84858714f
mkdir -p "$build_root"
build_root=$(cd -- "$build_root" && pwd)
z3_install=${VFY_Z3_WASM_PREFIX:-"$build_root/z3-install"}

if ! command -v emcmake >/dev/null; then
    printf '%s\n' 'Активируйте Emscripten 4.0.10 командой source emsdk_env.sh.' >&2
    exit 1
fi

if [[ ! -f "$z3_install/lib/cmake/z3/Z3Config.cmake" ]]; then
    if [[ -n ${VFY_Z3_WASM_PREFIX:-} ]]; then
        printf '%s\n' 'В VFY_Z3_WASM_PREFIX отсутствует сборка Z3 для WebAssembly.' >&2
        exit 1
    fi
    if [[ ! -d "$build_root/z3-src/.git" ]]; then
        git clone --quiet --depth 1 --branch z3-4.13.3 https://github.com/Z3Prover/z3.git "$build_root/z3-src"
    fi
    if [[ $(git -C "$build_root/z3-src" rev-parse HEAD) != "$z3_revision" ]]; then
        printf '%s\n' 'Ревизия исходников Z3 отличается от указанной в сценарии сборки.' >&2
        exit 1
    fi
    emcmake "$cmake_bin" -S "$build_root/z3-src" -B "$build_root/z3-build" \
        -DCMAKE_BUILD_TYPE=Release '-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG -fexceptions' \
        '-DCMAKE_C_FLAGS_RELEASE=-O2 -DNDEBUG' -DCMAKE_INSTALL_PREFIX="$z3_install" \
        -DCMAKE_INSTALL_LIBDIR=lib -DZ3_BUILD_LIBZ3_SHARED=OFF \
        -DZ3_BUILD_EXECUTABLE=OFF -DZ3_BUILD_TEST_EXECUTABLES=OFF -DZ3_SINGLE_THREADED=ON \
        -DZ3_INCLUDE_GIT_HASH=OFF -DZ3_INCLUDE_GIT_DESCRIBE=OFF
    "$cmake_bin" --build "$build_root/z3-build" --parallel "$jobs"
    "$cmake_bin" --install "$build_root/z3-build"
fi

emcmake "$cmake_bin" -S "$root" -B "$build_root/vfy-build" \
    -DCMAKE_BUILD_TYPE=Release -DZ3_DIR="$z3_install/lib/cmake/z3"
"$cmake_bin" --build "$build_root/vfy-build" --target vfy_web --parallel "$jobs"

dist="$build_root/dist"
mkdir -p "$dist/examples/broken"
cp "$root/web/"{index.html,style.css,app.js,worker.js} "$dist/"
cp "$root/web/"{invariants.html,invariants.css,invariants.mjs,sum-invariant.mjs} "$dist/"
cp "$build_root/vfy-build/"{vfy.mjs,vfy.wasm} "$dist/"
cp "$root/examples/"*.vfy "$dist/examples/"
cp "$root/examples/broken/"*.vfy "$dist/examples/broken/"
cp "$root/third_party/PicoSAT-LICENSE.txt" "$dist/"
cp "$root/web/Z3-LICENSE.txt" "$dist/"
printf 'Готовый сайт: %s\n' "$dist"
