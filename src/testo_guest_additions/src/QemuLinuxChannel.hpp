
#pragma once

#include "Channel.hpp"

struct QemuLinuxChannel: Channel {
	QemuLinuxChannel();
	~QemuLinuxChannel();

	QemuLinuxChannel(QemuLinuxChannel&& other);
	QemuLinuxChannel& operator=(QemuLinuxChannel&& other);

	size_t read(uint8_t* data, size_t size) override;
	size_t write(uint8_t* data, size_t size) override;

	int recording_fd() const override { return fd; }

	int fd = -1;
};
