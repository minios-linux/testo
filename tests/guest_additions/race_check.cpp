// Standalone race-detector check; no hypervisor, input or system-service access.
#include <testo_guest_additions/src/ExecuteContext.hpp>
#include <testo_guest_additions/src/ServiceLock.hpp>
#include <atomic>
#include <cassert>
#include <cstring>
#include <future>
#include <iostream>
#include <thread>
#include <unistd.h>
#include <vector>

static volatile int canary = 0;
int main(int argc, char** argv) {
	if (argc == 2 && !std::strcmp(argv[1], "--canary")) {
		// Expected to fail under TSan: proves that instrumentation is active.
		std::thread a([] { for (int i=0;i<100000;++i) ++canary; });
		std::thread b([] { for (int i=0;i<100000;++i) ++canary; });
		a.join();b.join();return 0;
	}
	ExecuteContext context;
	for (int round=0;round<20;++round) {
		std::async(std::launch::async,[&] { context.begin(nlohmann::json::object()); }).get();
		std::vector<std::future<void>> workers;
		for (int worker=0;worker<8;++worker) workers.push_back(std::async(std::launch::async,[&,worker] {
			for (int i=0;i<100;++i) {
				const auto key=std::to_string(worker)+":"+std::to_string(i);
				context.set_var(key,key,true);assert(context.get_var(key)==key);
			}
		}));
		for (auto& worker:workers) worker.get();
		std::async(std::launch::async,[&] { assert(context.finish().size()==800);context.cancel(); }).get();
	}
	char directory[]="/tmp/ga-race-service.XXXXXX";
	assert(::mkdtemp(directory));
	const auto path=std::string(directory)+"/service.lock";
	std::atomic<int> owners{0};
	std::vector<std::future<void>> contenders;
	for (int i=0;i<8;++i) contenders.push_back(std::async(std::launch::async,[&] {
		for (int n=0;n<100;++n) {
			ServiceLock lock(path.c_str());
			if (lock) {
				assert(owners.fetch_add(1)==0);
				std::this_thread::yield();
				assert(owners.fetch_sub(1)==1);
			}
		}
	}));
	for (auto& contender:contenders) contender.get();
	assert(owners.load()==0);
	::unlink(path.c_str());::rmdir(directory);
	std::cout << "PASS execution context and concurrent service locks" << std::endl;
}
