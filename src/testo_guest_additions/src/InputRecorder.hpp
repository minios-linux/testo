#pragma once
#include <stdexcept>

// No error frame may be queued for a future peer after disconnection.
struct RecordingDisconnected: std::runtime_error {
	using std::runtime_error::runtime_error;
};
// Idle EOF has no half-consumed acknowledgement. Keep the virtio port open
// while returning to framed commands, so a new peer's first request survives.
struct RecordingPeerClosed: RecordingDisconnected {
	using RecordingDisconnected::RecordingDisconnected;
};
struct Channel;
// Capture input only while the host explicitly holds a recording session.
void record_input(Channel& channel);
