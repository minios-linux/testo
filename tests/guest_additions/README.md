# Guest Additions regression tests

Use a disposable Linux QEMU VM. These tests inject keyboard and pointer input,
create temporary input devices, and transfer a temporary file. Never select a
working desktop or an irreplaceable VM.

The VM needs the freshly built Guest Additions package, its `negotiator.0`
virtio channel, and a separate running QEMU guest agent on
`org.qemu.guest_agent.0` for control independent of the service under test.
The full integration gate currently uses a LightDM X11 session on `:0` and
`/var/run/lightdm/root/:0` for its independent Xlib pointer oracle.

```sh
cmake --build build --target testo_unit_tests testo-guest-additions-package testo_ga_record_test_client -j4
build/out/sbin/testo_unit_tests
cc -std=gnu11 -Wall -Wextra -Werror -O2 -static tests/guest_additions/input_fixture.c -o /tmp/ga-input-fixture
python3 tests/guest_additions/recording_smoke.py \
    --vm "$DISPOSABLE_VM" --uri qemu:///session --confirm-disposable \
    --input-fixture /tmp/ga-input-fixture --output /tmp/ga-recording-results.json
```

The gate verifies left/right/middle buttons, absolute pointer coordinates against
Xlib, wheel directions, repeated recordings on one connection, disconnects both
idle and during a fragmented acknowledgement, acknowledgement timeout, keyboard
and relative-pointer hotplug, keyboard repeat, concurrent CLI variable updates,
and a 1 MiB copy in/out round trip. Temporary relays must disappear after every
session. Run the gate once with systemd startup and once with SysV startup.

`testo_ga_record_test_client` exercises the actual C++ protocol client rather
than the Python test peer. Invoke it with an explicit libvirt URI and disposable
VM name, send test input, and stop with Ctrl+Super+P. A successful run prints
`RECORDING_COMPLETE` after also checking availability on the same connection.
This executable is a test-only CMake target and is not installed in packages.

For a focused X11 check of the click barrier, including a deliberate delay
before each acknowledgement, run:

```sh
python3 tests/guest_additions/pointer_barrier_smoke.py \
    --vm "$DISPOSABLE_VM" --confirm-disposable --output /tmp/ga-click-barrier.json
```

This records the X11 button mask before and after acknowledging both the press
and release. It does not depend on an external recorder or neural-network model.

The input fixture creates a device only for a short, bounded test and destroys
it before exiting. The Python gate does not create or delete VMs: clean up the
disposable VM and its dedicated overlay in the surrounding test harness.

## Init-wrapper and real service checks

```sh
python3 tests/guest_additions/test_init_scripts.py
python3 tests/guest_additions/service_smoke.py --vm "$DISPOSABLE_VM" \
    --confirm-disposable --output /tmp/ga-service-results.json
```

The first command tests both init wrappers with fake commands and needs no
service or root privileges. The second needs a running SysV instance in an
explicitly disposable guest, with systemd management of that service disabled.
It checks each restart command's own exit status, a changed PID and protocol
availability; a later successful status query cannot hide a failed restart.
The recording gate also checks eight rapid idle reconnects without retries of
the first request. Intentional partial-frame resets require a readiness probe;
transport failures may be retried there, but invalid protocol replies fail.

## Host screenshot stream regression

```sh
cmake --build build --target testo_stream_buffer_tests
build/out/sbin/testo_stream_buffer_tests
```

This standalone target compiles the actual libvirt Stream wrapper against
controlled test doubles, not a live VM. It covers empty and fragmented streams,
exact buffer capacity, a 1920x1440 RGB payload inside the existing ten-MB buffer,
real overflow, boundary sentinels and transport errors. Overflow must abort
exactly once. The doubles are linked only into this test executable.
This is foundational recorder coverage, not an end-to-end recorder acceptance.

## Desktop capability discovery
