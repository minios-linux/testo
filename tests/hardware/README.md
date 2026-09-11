# Local video and platform qualification

`video_matrix.py` creates fresh Testo-owned VMs from explicit local MiniOS XFCE
ISO artifacts and never changes interpreter defaults or source images. It records
input checksums, parser results, actual domain XML, JUnit, screenshots and cleanup.
The graphical assertion opens a terminal and prints a marker computed from two
parts, so the typed command itself cannot satisfy the expected output. A second
assertion checks the guest's actual BIOS/UEFI state through `/sys/firmware/efi`.

```sh
python3 tests/hardware/video_matrix.py \
    --iso "$TRIXIE_LOCAL_ISO" --iso "$EXCALIBUR_LOCAL_ISO" \
    --interpreter "$PWD/build/out/sbin/testo" --reference /usr/bin/testo \
    --uefi /usr/share/ovmf/OVMF.fd --output /tmp/video-qualification-new \
    --scope graphical --confirm-disposable
```

The image paths must be under `/build/minios-live/build/iso/`. Matching checksum
sidecars are verified. Only a dedicated prefix is created/removed. The default
matrix compares automatic video selection, QXL and virtio under BIOS and UEFI.
Negative cases remain failures; an overall nonzero exit is expected when the
current automatic adapter does not support the graphical fixture.

`--scope lifecycle` runs boot-firmware-only start/stop/restart tests without a
graphical assertion or a guest OS. It is not a headless Linux distribution boot
qualification. `--jobs 1` serializes the tests; the default is two VMs at a time.

## Native Q35 comparison

`--platform q35-native --adapters qxl virtio` adds a test-only pre-start barrier.
Testo creates and owns the stopped domain; the harness verifies that it belongs
to its current prefix, then applies a native Q35/PCIe/SATA XML profile before
allowing the same ordinary scenario to continue. This is not a supported public
machine-type attribute and must not be presented as one.

The profile handles only this fixture's freshly created IDE disk/CD-ROM pair.
It does not modify existing user VMs, migrate valuable disks, or rewrite snapshots.
Failed XML definitions and failed graphical assertions are recorded and cleaned,
not converted into successful tests. Use a new output directory for every run.

The initial lifecycle prototype contained unsupported suspend/resume actions;
those parser rejections are retained in old evidence but are not lifecycle passes.
The maintained lifecycle path uses the supported start/stop actions only.

## Non-graphical Linux guest workflow

```sh
python3 tests/hardware/headless_vm.py --base-vm "$STOPPED_BASE" \
    --interpreter "$PWD/build/out/sbin/testo" --reference /usr/bin/testo \
    --uefi /usr/share/ovmf/OVMF.fd \
    --ga-package "$PWD/build/out/pkg/testo-guest-additions.deb" \
    --output /tmp/headless-qualification-new --confirm-disposable
```

This separate gate boots fresh BIOS and UEFI copies of an already-installed
base image, installs the exact supplied GA package through an independent control
channel, then stops X11 only in those copies. It checks actual firmware mode,
zero active-window geometry without X11, command execution, binary transfer,
metadata and guest-side SHA-256. It records the installed agent version/hash.
The base must support both firmware modes and include independent QGA control.
The accepted test uses an installed Trixie base; it is not Devuan GA qualification.

An earlier headless probe used the baseline external agent, which returned an
error without a display. Those failures are retained as baseline evidence, not
accepted as a result for the supplied in-tree GA package. All temporary VM/disk
state is removed through Testo; the original base remains stopped and unchanged.

## Touch/multitouch

`touch_smoke.py` uses a disposable copy of a stopped graphical base VM and waits for an actual Guest Additions handshake before testing. It verifies the QEMU `virtio-multitouch-pci` device at evdev level, simultaneous slots/tracking IDs, direct tap/swipe/move, JS-selectable targets, and selector timeout with no injected contact. The guest loads `virtio_input` explicitly so kernel-driver availability is distinguished from QEMU device creation.

```sh
python3 tests/hardware/touch_smoke.py --base-vm minios-standard-ru-minios \
  --interpreter build/out/sbin/testo --reference /usr/bin/testo \
  --nn-fixture build/out/sbin/testo_recorder_nn_fixture \
  --output /tmp/touch-acceptance --confirm-disposable
```

## Open UI selector

`ui_smoke.py` checks the model-independent open `ui "TextButton"` path in a disposable graphical VM. It runs a dedicated NN fixture on a private port, confirms reference/fork grammar parity, waits for a deterministic text button, moves and clicks it without `.from_top()` disambiguation, checks the GTK-side click counter, verifies an already-visible wheel target, and checks explicit rejection of the unsupported `Arrow` class. The 2026-09-11 accepted run is `/build/testo/work/ui-grammar-20260911/acceptance-07/RESULTS.json`.
