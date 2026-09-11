#include "Screenshot.hpp"
#include <qemu/Host.hpp>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdexcept>
#include <sys/wait.h>
#include <unistd.h>

namespace recorder {
namespace {
constexpr size_t limit=64u*1024u*1024u;
struct Child {
	pid_t pid=-1;
	int fd=-1;
	~Child() {
		if (fd>=0) ::close(fd);
		if (pid>0) { ::kill(pid,SIGKILL); while (::waitpid(pid,nullptr,0)<0 && errno==EINTR) {} }
	}
};
}
int screenshot_helper(const std::string& uri, const std::string& vm) {
	auto connection=vir::connect_open(uri);
	auto domain=connection.domain_lookup_by_name(vm);
	if (domain.state()!=VIR_DOMAIN_RUNNING) throw std::runtime_error("Selected VM is not running");
	auto stream=connection.new_stream();
	domain.screenshot(stream);
	std::vector<uint8_t> bytes;
	try { bytes=stream.recv_bounded(limit); stream.finish(); }
	catch (...) { ::virStreamAbort(stream.handle); throw; }
	for (size_t sent=0; sent<bytes.size();) {
		const auto n=::write(STDOUT_FILENO,bytes.data()+sent,bytes.size()-sent);
		if (n<0 && errno==EINTR) continue;
		if (n<=0) throw std::runtime_error("Cannot return screenshot data");
		sent+=static_cast<size_t>(n);
	}
	return 0;
}
std::vector<uint8_t> screenshot(const std::string& uri,const std::string& vm,const std::function<void()>& check) {
	check();
	int pipefd[2];
	if (::pipe2(pipefd,O_CLOEXEC)<0) throw std::runtime_error("Cannot create screenshot helper pipe");
	Child child;
	child.pid=::fork();
	if (!child.pid) {
		::close(pipefd[0]);
		if (::dup2(pipefd[1],STDOUT_FILENO)<0) ::_exit(126);
		::close(pipefd[1]);
		::execl("/proc/self/exe","testo-recorder","--capture-helper",uri.c_str(),vm.c_str(),static_cast<char*>(nullptr));
		::_exit(127);
	}
	::close(pipefd[1]); child.fd=pipefd[0];
	if (child.pid<0) throw std::runtime_error("Cannot start screenshot helper");
	if (::fcntl(child.fd,F_SETFL,O_NONBLOCK)<0) throw std::runtime_error("Cannot configure screenshot pipe");
	const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(15);
	std::vector<uint8_t> bytes;
	uint8_t buffer[65536];
	while (true) {
		check();
		if (std::chrono::steady_clock::now()>=deadline) throw std::runtime_error("Screenshot helper timed out");
		pollfd p{child.fd,POLLIN,0};
		const int result=::poll(&p,1,100);
		if (result<0 && errno==EINTR) continue;
		if (result<0 || p.revents&(POLLERR|POLLNVAL)) throw std::runtime_error("Screenshot pipe failed");
		if (!result) continue;
		const auto n=::read(child.fd,buffer,sizeof(buffer));
		if (n<0 && (errno==EAGAIN || errno==EINTR)) continue;
		if (n<0) throw std::runtime_error("Cannot read screenshot helper output");
		if (!n) break;
		if (static_cast<size_t>(n)>limit-bytes.size()) throw std::runtime_error("Screenshot exceeds byte limit");
		bytes.insert(bytes.end(),buffer,buffer+n);
	}
	int status=0;
	while (true) {
		const auto exited=::waitpid(child.pid,&status,WNOHANG);
		if (exited==child.pid) { child.pid=-1;break; }
		if (exited<0 && errno!=EINTR) throw std::runtime_error("Cannot reap screenshot helper");
		check();
		if (std::chrono::steady_clock::now()>=deadline) throw std::runtime_error("Screenshot helper did not exit");
		::usleep(10000);
	}
	if (!WIFEXITED(status) || WEXITSTATUS(status)!=0 || bytes.empty()) throw std::runtime_error("Screenshot helper failed");
	return bytes;
}
}
