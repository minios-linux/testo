# Guest Additions protocol

This document records the Guest Additions wire protocol implemented by the open-source fork. It is a maintenance reference for the public host and local CLI channels.

## Framing and common envelope

Host requests and normal guest responses are JSON frames. Each JSON frame is prefixed by a 32-bit byte length, followed by exactly that many UTF-8 JSON bytes. Current x86 QEMU interoperability uses little-endian framing.

Every request sent by the host protocol library contains `version` in addition to `method`. Each normal response sent by Guest Additions also contains its own `version`.

Typical request:

```json
{"method":"get_tmp_dir","version":"3.6.8"}
```

Typical successful response:

```json
{"success":true,"result":{"path":"/tmp"},"version":"3.6.8"}
```

For protocol versions before 2.2.10, `error` is plain text. From 2.2.10 onward it is a base64-encoded, NUL-terminated error string. File streaming changed at 2.2.8: older peers embed base64 data in JSON; newer peers use raw 64-bit-length-prefixed payloads after the JSON metadata frame.

The guest reads the complete four-byte JSON length prefix before decoding it, so fragmented stream reads do not desynchronize the channel.

Decoded output and encoded errors must contain a terminating NUL byte. An empty base64 field or a payload without that terminator is rejected as a protocol error. A properly encoded empty string (`AA==`) remains valid.

## Supported host-channel methods

| Method | Request payload | Successful response / following data |
| --- | --- | --- |
| `check_avaliable` | no args | `result: {}` |
| `get_tmp_dir` | no args | `result.path` |
| `get_file_info` | `args.path` | `result.size` as a 64-bit-capable JSON integer |
| `active_window` | no args | top-level `x`, `y`, `width`, `height`; all zero when no usable active window exists |
| `record` | no args | Linux/QEMU input stream with top-level `status` and event fields |
| `copy_file` | `args[]` entries with destination `path` and `content` | `result: {}`; from 2.2.8, `content: null` is followed by raw `uint64` length + bytes |
| `copy_files_out` | positional `args: [src, dst]` | metadata array, then one raw `uint64` length + byte stream per file from 2.2.8 |
| `execute` | positional command in `args[0]`, optional `vars` object | zero or more `status: pending` frames, then one `status: finished` frame |
| `mount` | `folder_name`, `guest_path`, `permanent` | top-level `was_indeed_mounted` |
| `get_shared_folder_status` | `folder_name` | `result.name`, `result.is_mounted`, and `result.guest_path` when mounted |
| `umount` | `folder_name`, `permanent` | top-level `was_indeed_umounted` |

`get_file_info` accepts only an absolute path to a regular file. Missing paths, relative paths and directories are errors. This is the metadata preflight used by `remotefile` before any attachment data is downloaded.

For `copy_files_out`, directory entries contain only `path`. File entries contain `src`, `path`, `content`, and on the streaming protocol `content_size`. The `dst` argument is host-side destination metadata; the guest does not write to that host path.

The streaming size field is 64 bit. Values above 4 GiB are preserved in `get_file_info.size`, `copy_files_out.content_size`, and the following raw transfer length.

On Linux, `active_window` discovers local X11 displays without requiring systemd/logind. It uses the X11 Unix socket plus available MIT-MAGIC-COOKIE authority files and queries `_NET_ACTIVE_WINDOW`, then translates the client window origin to root coordinates. Normal and Linux abstract X11 sockets are supported. If no authenticated display, active window, or geometry is available, the method succeeds with zeroes.

## Execute streaming

On Linux, Guest Additions executes the requested command with `2>&1`, so stderr and stdout share the same stream. While the process runs, output is delivered as frames shaped like:

```json
{"success":true,"result":{"status":"pending","stdout":"<base64 NUL-terminated bytes>"}}
```

The final frame has `status: "finished"`, integer `exit_code`, and the updated variable collection in `vars`. Host-side `exec expect` is evaluated only after a zero exit code and searches the combined streamed output with an ECMAScript regular expression.

## Local CLI-channel methods

The local `/var/run/testo-guest-additions.sock` handler additionally exposes `set_var` and `get_var`. They share the same execution variable context as host `execute` calls.

| Method | Request | Successful response |
| --- | --- | --- |
| `set_var` | `var_name`, `var_value`, `global` | `success: true` |
| `get_var` | `var_name` | top-level `var_value` |

These methods are intended for `testo-guest-additions-cli`; they are not additional host actions. The CLI forwards the requested variable name unchanged for `get <var_name>`.

## Input recording

The host library provides `GuestAdditions::record(callback)`, and the Linux QEMU guest service implements its capture backend. This is a protocol-library API, not a new DSL action or a standalone recorder application. Other guest transports reject the capture request.

Recording starts with `{"method":"record","version":"3.6.8"}`. Unlike `execute`, these frames keep `status` and event fields at the top level rather than inside `result`:

| Status | Fields | Client behavior |
| --- | --- | --- |
| `pending` | `type`, `code`, `value` | Forward the event to the callback. Type 0 is keyboard input; type 1 is a pointer button or wheel. Linux key codes and press/repeat/release values are preserved. Vertical wheel events use code 8 with signed values. |
| `match` | `x`, `y` | Process the screenshot target, then acknowledge with `{"status":"ready"}`. Left-button press and release use this exchange. |
| `move` | `x`, `y` | Forward the pointer position without an acknowledgement. Other pointer buttons use this before their `pending` event. |
| `finished` | no event fields | End the recording. The next ordinary request or recording may use the same connection. |

The callback is synchronous and must be present. `match` is acknowledged only after it returns successfully; callback exceptions, malformed statuses, guest errors and transport errors propagate to the caller. After an exception, discard the connection rather than treating an unfinished stream as an ordinary command response.

### Linux capture and cleanup

Capture is active only during an explicit recording request. It reads keyboard and ordinary mouse/tablet devices from `/dev/input/event*`. Keyboard input remains available to the desktop. Pointer devices use temporary uinput relays and exclusive source grabs so a left click cannot reach the desktop before its screenshot has been processed. The relay devices are excluded from capture to prevent feedback loops. Input events are not logged to files.

Absolute and relative pointers, button press/release, vertical wheel events, keyboard repeats and device hotplug are supported. Newly attached devices are discovered during a session. Pointer coordinates are obtained from the X11 server in root coordinates, not approximated by scaling raw device values; rounding can therefore differ by one pixel from clients that use raw-axis scaling. Current absolute coordinates are initialized on the relay even if the physical device has not moved since recording began.

Ctrl+Super+P terminates recording with either left or right modifiers. The stop state is checked after each keyboard event, including short chords within a single batch. All grabs and relay devices are released before `finished` is sent.

Acknowledgements and writes have a 30-second deadline, shared across fragmented reads or writes of the same frame. Acknowledgement frames are limited to 64 KiB and must contain `status: ready`. A disconnected peer is handled without queuing an error response for a future connection. Missing acknowledgements, input overflow and other failures abort capture and release input resources. A dropped evdev event batch causes an explicit error instead of silently producing an incomplete recording.

A timeout after part of an acknowledgement has been consumed, an invalid frame length, or a failed write resets the transport rather than interpreting the remaining bytes as a command. Recording error replies also use bounded writes. After a reset the guest reopens its virtio port asynchronously: the host must establish availability before sending ordinary commands; a successful connection to libvirt's Unix listener alone is not a readiness signal. An idle disconnect without a partially consumed frame leaves the virtio port open, avoiding loss of the next peer's first request. Normal `finished` completion also does not reset the channel.

The backend requires guest access to evdev and, for pointer recording, `/dev/uinput` (or `/dev/input/uinput`) and a usable local X11 session. It does not require libsystemd, Xlib or libudev as runtime libraries. The guest binaries remain static, and both SysV and systemd startup remain available. Native Wayland window discovery, touch/multitouch, and non-QEMU guest recording are not implemented.

### X11 response handling

X11 socket transfers use non-blocking reads/writes under a shared two-second
request deadline. A short socket receive timeout or temporary backpressure is
not treated as a missing display. The last verified display/authority paths are
tried before another process scan; cookies are reread, not cached. A failed cached
session falls back to discovery. Headless geometry still degrades to zero.

### Execution-variable synchronization

The host worker and local CLI share an execution context guarded by scoped mutex locks. An explicit begin/finish/cancel state makes variables available only during an `exec` action; no mutex ownership crosses worker threads. Initial values are validated before publication, and exceptions close the context. The wire representation and sticky `global` marker behavior are unchanged.

### Service lifecycle

The Linux service holds a separate, close-on-exec instance lock across daemonization. A duplicate start is rejected before changing the PID file or local socket. SysV `stop` waits for the old process to release its channel and lock before returning, so an immediate restart cannot create a competing instance. Invalid PID-file contents and PID values at or below one are ignored. Both init wrappers implement `restart` and `force-reload` as a checked stop followed by start. They propagate stop failures instead of starting a competing process, and preserve argument boundaries. The historical binary status exit-code convention is unchanged.

## Validation

The supported core is covered by fake-channel/unit protocol tests, local PTY framing tests, real QEMU/libvirt virtio-channel VM smoke tests, and large-transfer size checks. Recording-specific regressions cover callback ordering, stop chords, bounded acknowledgements, fragmented/disconnected channels, and concurrent execution-variable access. The reproducible guest integration gate is documented in `tests/guest_additions/README.md`.

An interrupted raw `copy_files_out` transfer does **not** automatically resynchronize the stream. The remaining payload must be drained or the guest channel restarted before starting a new framed request.
