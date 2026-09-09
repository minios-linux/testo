#include <coro/Application.h>
#include <qemu/Host.hpp>
#include "testo/backends/qemu/QemuGuestAdditions.hpp"
#include <iostream>

int main(int argc, char** argv) {
	if (argc != 3) { std::cerr << "Usage: record_client <libvirt-uri> <disposable-vm>\n"; return 2; }
	int result = 0;
	coro::Application application([&] {
		try {
			auto connection = vir::connect_open(argv[1]);
			auto domain = connection.domain_lookup_by_name(argv[2]);
			QemuGuestAdditions guest(domain);
			if (!guest.is_avaliable()) throw std::runtime_error("Guest is unavailable");
			guest.record([](const nlohmann::json& frame) { std::cout << frame.dump() << std::endl; });
			if (!guest.is_avaliable()) throw std::runtime_error("Channel was not reusable after recording");
			std::cout << "RECORDING_COMPLETE" << std::endl;
		} catch (const std::exception& error) {
			std::cerr << error.what() << std::endl;
			result = 1;
		}
	});
	application.run();
	return result;
}
