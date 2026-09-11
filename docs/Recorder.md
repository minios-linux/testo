# Guest scenario recorder

`testo-recorder` records an explicitly selected, already running Linux/QEMU
virtual machine through its Guest Additions channel. It does not read host input
devices, create VMs, or change global libvirt settings. The recorder is built from
this repository and does not invoke an external recorder or a neural-network model.

## Recording

```sh
testo-recorder --user --vm my-test-vm --path /home/user/tests/recording.testo
```

Select system libvirt by omitting `--user`, or use an explicit local
`--uri qemu:///session` or `--uri qemu:///system`. Remote libvirt connections are
not supported by this version because the negotiated Guest Additions channel is
a local Unix socket. The guest must have the recording-capable Guest Additions
service running on `negotiator.0`, evdev/uinput access, and an X11 session for
pointer coordinates. Release all keys and mouse buttons before starting.

The output directory must already exist. The `.testo` file must not exist;
existing files, directories and symlinks are never overwritten. Output is staged
privately and published only after normal completion and successful conversion.

Press **Ctrl+Super+P in the guest** to finish and publish. **Ctrl+C in the recorder**
or SIGTERM cancels the recording without publishing a scenario. `--duration N`
is a maximum session duration in seconds (1–86400, default 86400), not a request
to publish an interrupted recording. Cancellation and timeout close the channel,
letting Guest Additions release the input relays.

## Generated scenario

The result is a reusable macro, not a machine definition or boot script:

```testo
include "recording.testo"

# Declare the test machine in the surrounding scenario.
test reproduce {
    vm {
        start
        # Restore the same application state used during recording.
        recording()
    }
}
```

Use `--macro NAME` to change the macro name. The generated file and its
`recording-assets-*` sibling directory belong together. Image paths are relative
to the generated file. A private `session.json` retains the completed event stream
for diagnostics; it contains key events and must be handled as sensitive data.
Do not record passwords or other secrets. Files use mode 0600 and asset
directories use mode 0700.

## Images and coordinates

`--target-mode images` is the default. Before a left-button press is delivered to
the desktop, the recorder captures a bounded screenshot and creates a PNG
reference near the target. A crop expands when it has multiple exact occurrences
in the recorded screenshot. The generated `img` selector preserves the exact
pointer offset within the crop. A separate capture helper is terminated and
reaped on timeout or cancellation; encoded screenshots are limited to 64 MiB and
decoded images to 64 million pixels.

Right/middle buttons, drag endpoints and wheel actions use recorded coordinates
or the existing cursor location, because the current GA protocol has a screenshot
acknowledgement barrier only for left-button events. `--target-mode coordinates`
disables screenshots entirely. Drag paths are represented by their endpoints;
intermediate free pointer motion is not present in the current GA wire stream.
Overlapping mouse buttons and unsupported key/button codes are rejected rather
than silently approximated. Older GA wheel events have no coordinates, so keep
the cursor at the last recorded click/drag location when recording a scroll.

Image replay uses the interpreter's normal image matcher and sharing boundary.
Pass `--allowed-sharing-directory` for the directory containing these test assets.
Templates can require review when the application has hover effects, animation,
changing text, a different theme, or a changed resolution. Ambiguous or missing
matches remain replay failures; the recorder does not silently fall back to a click.

## Keys, repeats and timing

The default `--keyboard-mode events` holds modifiers across ordinary key presses
and emits one `press` for each key-down or repeat event. This avoids counting both
recorded repeat events and native replay autorepeat. It is layout-dependent and
does not infer text. `--keyboard-mode holds` instead reproduces physical holds and
releases, ignoring explicit repeat frames and leaving autorepeat to the guest.
This mode is appropriate for simultaneous non-modifier chords or held-key actions.

`--timing recorded` preserves gaps of at least 20 ms between emitted actions.
`--timing none` omits these delays. The terminal stop chord is excluded and any
remaining held modifiers/buttons are balanced before the macro ends.

A completed event document can be converted again, using coordinates only:

```sh
testo-recorder --events recording-assets-XYZ/session.json --path converted.testo
```

## Build and package

```sh
cmake -S . -B build-recorder -DTESTO_RECORDER_ONLY=ON
cmake --build build-recorder --target testo-recorder-package testo_recorder_tests -j4
build-recorder/out/sbin/testo_recorder_tests
```

The minimal build avoids interpreter, libguestfs and NN/model dependencies.
Use a Bookworm build environment for a package intended for Debian 12.
The package installs `/usr/bin/testo-recorder` and this documentation.
Tests and VM fixtures are described in `tests/recorder/README.md`.
