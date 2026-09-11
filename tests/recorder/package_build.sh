#!/bin/bash
# Run inside an isolated Debian build environment, never on a production root.
set -euo pipefail
SOURCE="${1:?source directory required}"
OUT="${2:?output directory required}"
mkdir -p "$OUT"
trap 'rc=$?; echo "Build acceptance failed with status $rc"; for log in "$OUT"/*.log; do echo "--- $log"; tail -50 "$log"; done; exit "$rc"' ERR
cmake -S "$SOURCE" -B /tmp/recorder-build -DTESTO_RECORDER_ONLY=ON -DCMAKE_BUILD_TYPE=Release > "$OUT/configure.log" 2>&1
cmake --build /tmp/recorder-build --target testo-recorder-package testo_recorder_tests -j4 > "$OUT/build.log" 2>&1
/tmp/recorder-build/out/sbin/testo_recorder_tests > "$OUT/core-tests.log" 2>&1
python3 "$SOURCE/tests/recorder/cli_smoke.py" --recorder /tmp/recorder-build/out/sbin/testo-recorder > "$OUT/cli-tests.log" 2>&1
cp /tmp/recorder-build/out/pkg/testo-recorder.deb "$OUT/testo-recorder.deb"
dpkg-deb -f "$OUT/testo-recorder.deb" Package Version Depends > "$OUT/package-metadata.txt"
DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends "$OUT/testo-recorder.deb" > "$OUT/install.log" 2>&1
/usr/bin/testo-recorder --version > "$OUT/version.txt"
/usr/bin/testo-recorder --help > "$OUT/help.txt"
python3 "$SOURCE/tests/recorder/cli_smoke.py" --recorder /usr/bin/testo-recorder > "$OUT/installed-cli-tests.log" 2>&1
DEBIAN_FRONTEND=noninteractive apt-get purge -y testo-recorder > "$OUT/purge.log" 2>&1
test ! -e /usr/bin/testo-recorder
sha256sum "$OUT/testo-recorder.deb" > "$OUT/SHA256SUMS"
echo "PASS isolated source build, tests, package install, executable workflow and purge" > "$OUT/RESULT.txt"
