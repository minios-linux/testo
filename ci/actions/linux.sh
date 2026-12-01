#!/usr/bin/env bash
set -euo pipefail
format=$1
case $(uname -m) in
    x86_64) rid=linux-x64 ;;
    aarch64) rid=linux-arm64 ;;
    *) exit 2 ;;
esac
python3 ci/actions/onnx_sdk.py "$rid" "$PWD/sdk"
ext=${format,,}
export CMAKE_BUILD_PARALLEL_LEVEL=2
for backend in QEMU HYPERV; do
    cmake -S . -B build-actions -G Ninja \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_C_STANDARD=11 \
        -DCPACK_GENERATOR="$format" -DONNX_RUNTIME_DIR="$PWD/sdk" \
        -DTESTO_PACKAGE_ONNX_RUNTIME=ON -DTESTO_GUEST_ADDITIONS_HYPERVISOR="$backend"
    if [[ $backend == QEMU ]]; then
        cmake --build build-actions --target testo_unit_tests testo_stream_buffer_tests testo_recorder_tests
        for test in testo_unit_tests testo_stream_buffer_tests testo_recorder_tests; do
            build-actions/out/sbin/"$test"
        done
        mkdir -p dist
        for component in testo testo-nn-server testo-onnxruntime testo-recorder; do
            cmake --build build-actions --target "$component-package"
            cp "build-actions/out/pkg/$component.$ext" dist/
        done
    fi
    cmake --build build-actions --target testo-guest-additions-package
    mkdir -p "dist/${backend,,}"
    cp "build-actions/out/pkg/testo-guest-additions.$ext" "dist/${backend,,}/"
done
