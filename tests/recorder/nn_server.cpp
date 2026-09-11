// Test-only loopback NN protocol server: no global service or PID-file changes.
#include <testo_nn_server/Main.hpp>
#include <stdexcept>

int main(int argc, char** argv) {
	if (argc != 3) return 2;
	const auto port = std::stoul(argv[1]);
	if (port < 1024 || port > 65535) return 2;
	try {
		coro::Application application([&] {
			setup_logs({{"log_file",argv[2]},{"log_level","info"}});
			nn::onnx::Runtime runtime;
			coro::TcpAcceptor acceptor(asio::ip::tcp::endpoint(
				asio::ip::make_address("127.0.0.1"), static_cast<unsigned short>(port)));
			std::cout << "TEST_SERVER_READY" << std::endl;
			acceptor.run([](coro::StreamSocket<asio::ip::tcp> socket) {
				try {
					std::shared_ptr<Channel> channel(new Channel(std::move(socket)));
					MessageHandler handler(std::move(channel));
					handler.run();
				} catch (const std::exception& error) { std::cerr << error.what() << std::endl; }
			});
		});
		application.run();
		return 0;
	} catch (const std::exception& error) { std::cerr << error.what() << std::endl; return 1; }
}
