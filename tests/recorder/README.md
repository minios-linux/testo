# Recorder regression checks

## Unit and command-line tests

```sh
cmake -S . -B build-recorder -DTESTO_RECORDER_ONLY=ON
cmake --build build-recorder --target testo-recorder testo_recorder_tests -j4
build-recorder/out/sbin/testo_recorder_tests
python3 tests/recorder/cli_smoke.py --recorder build-recorder/out/sbin/testo-recorder
```

The converter tests cover keyboard repeats, modifiers, physical key holds,
stop-chord exclusion, balanced mouse drags, exact wheel tick counts, timing,
invalid events, private file publication, no replacement of existing files,
rollback, image bounds and cancellation during visual-target search.
The CLI test also rejects incomplete event documents and invalid arguments.
With `--interpreter FORK --interpreter REFERENCE`, it checks generated macros against
both interpreters using `--dry`; successful parsing is not a replay test.

## Actual guest recording and replay

Use only an explicitly disposable Linux/QEMU fixture. The named base VM must
be stopped, and its disk is used read-only as the backing image for fresh
Testo-owned guests. Do not select a production guest or an irreplaceable disk.
The base needs an installed bootable system, graphical X11/LightDM desktop,
GTK 3 Python bindings, pycairo, and Guest Additions. A separate QEMU guest agent
is used for diagnostic control independent of the service under test.

Build `testo_recorder_nn_fixture` in the full source build. It uses the normal
in-tree image matcher, binds only to loopback, and does not touch the global
NN service or PID file. It is not installed in a package.

```sh
python3 tests/recorder/vm_smoke.py --confirm-disposable \
  --base-vm "$STOPPED_BASE_VM" --output "$NEW_EVIDENCE_DIRECTORY" \
  --recorder "$RECORDER_BINARY" --interpreter "$TESTO_BINARY" \
  --reference /usr/bin/testo --nn-fixture "$NN_FIXTURE_BINARY" \
  --ga-package "$GUEST_ADDITIONS_DEB" --ga-regression
```

The gate records real input, then invokes the generated macro through Testo in
another fresh guest. It asserts the actual typed text, button application count,
click count, wheel delta and drag endpoint from the graphical fixture's JSON.
Both coordinate and PNG-target modes are exercised, followed by cancellation
and duration-limit checks. No image threshold is relaxed for the fixture.
The fixture pins Cairo font rasterization and waits for the window manager,
so a desktop startup race cannot silently change rendering or steal keyboard
focus. Input cleanup checks the actual X11 key state rather than QMP success.

`--ga-regression` additionally runs the full GA protocol gate through systemd
and direct SysV-script startup and checks real restart/reload PID changes.
This does not turn a systemd-booted guest into a SysV/Devuan boot qualification.
The harness always cleans its unique Testo prefixes and preserves the base.
Inspect `RESULTS.json`, logs and JUnit reports; an incomplete JSON document
or a successful cleanup alone is not a passed recorder acceptance.

## Debian 12 and sanitizers

`package_build.sh SOURCE OUTPUT` is intended to run inside a disposable
Bookworm build root. Required build packages include cmake, g++, make,
libvirt-dev, dpkg-dev, pkg-config, python3 and file. It builds the minimal
recorder, runs converter/CLI tests, installs the resulting package, exercises
the installed CLI and purges it. Do not run this script on the host root.
Keep the source snapshot and package SHA-256 with the evidence.

For ASan/UBSan, configure a separate minimal build with
`-fsanitize=address,undefined -fno-omit-frame-pointer` in C/C++ and linker flags.
Run `testo_recorder_tests` with `ASAN_OPTIONS=detect_leaks=1`.

The separate `tests/guest_additions/race_check.cpp` TSan probe checks execution
variables and service locking. `race_smoke.py` accepts an instrumented binary
and an explicit disposable guest. It requires both a clean positive run and a
control race detected with exit 66, then removes its uploaded binary.
Use `--race-check BINARY` to include this check in the VM acceptance above.
