#include "Scenario.hpp"
#include "Output.hpp"
#include "Targets.hpp"
#include "Screenshot.hpp"
#include <qemu/Host.hpp>
#include <testo_guest_additions_protocol/GuestAdditions.hpp>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <map>
#include <poll.h>
#include <set>
#include <signal.h>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace {
using Clock=std::chrono::steady_clock;
volatile sig_atomic_t interrupted=0;
void interrupted_handler(int signal) { interrupted=signal; }
struct Cancelled: std::runtime_error {
	int code;
	Cancelled(const std::string& reason,int code):std::runtime_error(reason),code(code) {}
};
void check_signal() { if (interrupted) throw Cancelled("Recording cancelled; no scenario published",128+interrupted); }

// Only the explicitly selected guest's negotiated Unix channel is opened.
// This class never reads host input devices or connects to an arbitrary network peer.
class GuestConnection: public GuestAdditions {
public:
	explicit GuestConnection(vir::Domain& domain) {
		auto xml=domain.dump_xml();std::string path;
		for (auto channel: xml.first_child().child("devices").children("channel"))
			if (std::string(channel.child("target").attribute("name").value())=="negotiator.0")
				path=channel.child("source").attribute("path").value();
		sockaddr_un address{};address.sun_family=AF_UNIX;
		if (path.empty() || path.size()>=sizeof(address.sun_path)) throw std::runtime_error("Guest has no usable negotiator.0 channel");
		std::memcpy(address.sun_path,path.c_str(),path.size()+1);
		fd=::socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
		if (fd<0) throw std::runtime_error("Cannot create guest channel socket");
		try {
			if (::connect(fd,reinterpret_cast<sockaddr*>(&address),sizeof(address))<0) {
				if (errno!=EINPROGRESS) throw std::runtime_error("Cannot connect to selected guest channel");
				wait(POLLOUT,Clock::now()+std::chrono::seconds(5));
				int error=0;socklen_t size=sizeof(error);
				if (::getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&size)<0 || error)
					throw std::runtime_error("Guest channel connection failed");
			}
			check_available();
		} catch (...) { ::close(fd);fd=-1;throw; }
	}
	~GuestConnection() override { if (fd>=0) ::close(fd); }
	void check_available() {
		expires=Clock::now()+std::chrono::seconds(5);
		send({{"method","check_avaliable"}});
		const auto reply=recv(65536);
		if (!reply.count("result") || !reply.at("result").is_object()) throw std::runtime_error("Unexpected availability response");
	}
	void record_for(unsigned seconds,const std::function<void(const nlohmann::json&)>& callback) {
		expires=Clock::now()+std::chrono::seconds(seconds);
		record(callback);
	}
private:
	int fd=-1;
	bool header=true;
	Clock::time_point expires=Clock::now()+std::chrono::seconds(5), frame_deadline=expires;
	void wait(short event,Clock::time_point deadline) {
		while (true) {
			check_signal();
			if (Clock::now()>=expires) throw Cancelled("Recording duration or connection deadline exceeded; no scenario published",124);
			if (Clock::now()>=deadline) throw std::runtime_error("Guest recording frame timed out");
			pollfd p{fd,event,0};const int n=::poll(&p,1,100);
			if (n<0 && errno==EINTR) continue;
			if (n<0 || p.revents&(POLLERR|POLLNVAL)) throw std::runtime_error("Guest channel failed");
			if (n && p.revents&(event|POLLHUP)) return;
		}
	}
	void send_raw(const uint8_t* bytes,size_t size) override {
		const auto deadline=Clock::now()+std::chrono::seconds(30);
		while (size) {
			wait(POLLOUT,deadline);
			const auto n=::send(fd,bytes,size,MSG_NOSIGNAL);
			if (n<0 && (errno==EINTR || errno==EAGAIN)) continue;
			if (n<=0) throw std::runtime_error("Guest recording connection closed");
			bytes+=n;size-=static_cast<size_t>(n);
		}
	}
	void recv_raw(uint8_t* bytes,size_t size) override {
		bool first=true;
		while (size) {
			wait(POLLIN,header && first ? expires : frame_deadline);
			const auto n=::recv(fd,bytes,size,0);
			if (n<0 && (errno==EINTR || errno==EAGAIN)) continue;
			if (n<=0) throw std::runtime_error("Guest recording connection closed");
			if (header && first) frame_deadline=Clock::now()+std::chrono::seconds(30);
			first=false;bytes+=n;size-=static_cast<size_t>(n);
		}
		header=!header;
	}
};

void usage() {
	std::cout << "Usage: testo-recorder --vm NAME --path NEW.testo [--user | --uri URI]\n"
		"       [--macro NAME] [--target-mode images|coordinates] [--timing recorded|none]\n"
		"       [--keyboard-mode events|holds] [--duration SECONDS]\n"
		"       testo-recorder --events SESSION.json --path NEW.testo [--macro NAME]\n"
		"       testo-recorder --help | --version\n\n"
		"Records only the explicitly selected local Linux/QEMU guest.\n"
		"Stop in the guest with Ctrl+Super+P to publish; Ctrl+C cancels without output.\n"
		"The output is a macro to include and invoke inside a machine action block.\n";
}
unsigned duration(const std::string& text) {
	if (text.empty() || text.size()>5 || text.find_first_not_of("0123456789")!=std::string::npos)
		throw std::invalid_argument("Duration must be an integer from 1 to 86400 seconds");
	const auto n=std::stoul(text);
	if (!n || n>86400) throw std::invalid_argument("Duration must be from 1 to 86400 seconds");
	return static_cast<unsigned>(n);
}
std::vector<recorder::Event> offline_events(const std::string& path) {
	const int fd=::open(path.c_str(),O_RDONLY|O_NONBLOCK|O_CLOEXEC);
	if (fd<0) throw std::runtime_error("Cannot open recorded event document");
	std::string text;char buffer[8192];
	try {
		struct stat st{};
		if (::fstat(fd,&st) || !S_ISREG(st.st_mode)) throw std::runtime_error("Event document must be a regular file");
		while (true) {
			const auto n=::read(fd,buffer,sizeof(buffer));
			if (n<0 && errno==EINTR) continue;
			if (n<0) throw std::runtime_error("Cannot read event document");
			if (!n) break;
			if (text.size()+size_t(n)>32u*1024u*1024u) throw std::runtime_error("Event document exceeds byte limit");
			text.append(buffer,n);
		}
		::close(fd);
	} catch (...) { ::close(fd);throw; }
	const auto document=nlohmann::json::parse(text);
	if (document.at("format")!=1 || document.at("complete")!=true || !document.at("events").is_array())
		throw std::runtime_error("Only completed format-1 recordings can be converted");
	std::vector<recorder::Event> result;
	for (const auto& item: document.at("events")) {
		if (!item.at("milliseconds").is_number_integer()) throw std::runtime_error("Invalid event timestamp");
		result.push_back({item.at("milliseconds").get<int64_t>(),item.at("frame"),{}});
		if (result.size()>100000) throw std::runtime_error("Too many recording events");
	}
	return result;
}
}

int main(int argc,char** argv) {
	try {
		if (argc==4 && std::string(argv[1])=="--capture-helper") return recorder::screenshot_helper(argv[2],argv[3]);
		if (argc==2 && std::string(argv[1])=="--version") { std::cout << TESTO_VERSION << '\n';return 0; }
		if (argc==2 && (std::string(argv[1])=="--help" || std::string(argv[1])=="help")) { usage();return 0; }
		std::map<std::string,std::string> options;
		const std::set<std::string> valued{"--vm","--path","--uri","--macro","--target-mode","--timing","--keyboard-mode","--duration","--events"};
		for (int i=1;i<argc;++i) {
			std::string name=argv[i];
			if (options.count(name)) throw std::invalid_argument("Duplicate option: "+name);
			if (name=="--user") { options[name]="true";continue; }
			if (!valued.count(name) || i+1==argc) throw std::invalid_argument("Unknown option or missing value: "+name);
			options[name]=argv[++i];
		}
		if (!options.count("--path") || (options.count("--vm")==options.count("--events")))
			throw std::invalid_argument("Specify --path and exactly one of --vm or --events");
		if (options.count("--uri") && options.count("--user")) throw std::invalid_argument("Use either --user or --uri");
		const std::string uri=options.count("--uri") ? options.at("--uri") : options.count("--user") ? "qemu:///session" : "qemu:///system";
		if (uri!="qemu:///session" && uri!="qemu:///system") throw std::invalid_argument("Only local QEMU libvirt URIs are supported");
		recorder::ScenarioOptions config;
		if (options.count("--macro")) config.macro=options.at("--macro");
		if (!recorder::valid_identifier(config.macro)) throw std::invalid_argument("Invalid macro name");
		const auto mode=options.count("--target-mode") ? options.at("--target-mode") : "images";
		if (mode!="images" && mode!="coordinates") throw std::invalid_argument("Unknown target mode");
		if (options.count("--timing")) {
			const auto& timing=options.at("--timing");
			if (timing!="recorded" && timing!="none") throw std::invalid_argument("Unknown timing mode");
			config.preserve_timing=timing=="recorded";
		}
		if (options.count("--keyboard-mode")) {
			const auto& keyboard=options.at("--keyboard-mode");
			if (keyboard!="events" && keyboard!="holds") throw std::invalid_argument("Unknown keyboard mode");
			config.physical_key_holds=keyboard=="holds";
		}
		const unsigned seconds=duration(options.count("--duration") ? options.at("--duration") : "86400");
		struct sigaction action{};action.sa_handler=interrupted_handler;::sigemptyset(&action.sa_mask);
		::sigaction(SIGINT,&action,nullptr);::sigaction(SIGTERM,&action,nullptr);
		recorder::Output output(options.at("--path"));
		std::vector<recorder::Event> events;
		if (options.count("--events")) events=offline_events(options.at("--events"));
		else {
			auto connection=vir::connect_open(uri);
			auto domain=connection.domain_lookup_by_name(options.at("--vm"));
			if (domain.state()!=VIR_DOMAIN_RUNNING) throw std::runtime_error("Selected VM must already be running");
			GuestConnection guest(domain);
			bool left_held=false;unsigned image_number=0;
			const auto start=Clock::now();
			auto check_session = [&] {
				check_signal();
				if (Clock::now()-start >= std::chrono::seconds(seconds))
					throw Cancelled("Recording duration exceeded; no scenario published",124);
			};
			std::cerr << "Recording guest " << domain.name() << ". Ctrl+Super+P saves; Ctrl+C cancels.\n";
			guest.record_for(seconds,[&](const nlohmann::json& frame) {
				check_signal();
				if (events.size()>=100000) throw std::runtime_error("Recording event limit exceeded");
				recorder::Event event{std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count(),frame,{}};
				if (mode=="images" && frame.at("status")=="match" && !left_held) {
					const auto bytes=recorder::screenshot(uri,options.at("--vm"),check_session);
					const auto image=recorder::decode_screenshot(bytes);
					const auto filename="target-"+std::to_string(++image_number)+".png";
					const auto target=recorder::image_target(image,frame.at("x").get<int>(),frame.at("y").get<int>(),output.assets()+"/"+filename,check_session);
					check_session();
					output.asset(filename,target.png);event.target=target.selector;
				}
				if (frame.at("status")=="pending" && frame.at("type")==1 && frame.at("code")==272)
					left_held=frame.at("value")==1;
				events.push_back(std::move(event));
			});
			guest.check_available();
		}
		check_signal();
		const auto text=recorder::scenario(events,config);
		nlohmann::json trace{{"format",1},{"complete",true},{"events",nlohmann::json::array()}};
		for (const auto& e: events) trace["events"].push_back({{"milliseconds",e.milliseconds},{"frame",e.frame}});
		const auto data=trace.dump(2);output.asset("session.json",{data.begin(),data.end()});
		output.publish(text);
		std::cout << "Saved " << options.at("--path") << " (" << events.size() << " events).\n";
		return 0;
	} catch (const Cancelled& error) { std::cerr << error.what() << '\n';return error.code; }
	catch (const std::exception& error) { std::cerr << "Recorder: " << error.what() << '\n';return 1; }
}
