
#pragma once

#include <sstream>
#include <iomanip>
#include "../IR/Test.hpp"
#include "../IR/Action.hpp"
#include "../IR/Macro.hpp"
#include "../IR/Expr.hpp"
#include "../Configs.hpp"

struct ReportWriter;
struct ReportWriterJUnit;
struct ReportWriterJUnit;

struct Reporter {
	Reporter(const ReporterConfig& config);
	~Reporter();

	Reporter(const Reporter& other) = delete;
	Reporter& operator=(const Reporter& other) = delete;

	void init(const std::vector<std::shared_ptr<IR::Test>>& _tests,
		const std::vector<std::shared_ptr<IR::TestRun>>& _tests_runs);

	void finish();
	fs::path launch_artifact_path(const std::string& name) const;

	//test stuff
	void skip_test();
	void prepare_environment(bool retry = false);
	void run_test();
	void test_passed();
	void test_failed(const std::string& message, const std::string& stacktrace, const std::string& failure_category,
		bool final_attempt = true, bool runtime_error = false);
	void retry_failed_test(size_t attempt, size_t total);
	void retries_exhausted(const std::string& test_name, int retries_done);
	void finish_failed_test();
	void set_failure_repl_mode(bool active);
	void error(const std::string& message);

	void print_statistics();

	//Controller stuff
	void create_controller(std::shared_ptr<IR::Controller> controller);
	void take_snapshot(std::shared_ptr<IR::Controller> controller, const std::string& snapshot);
	void restore_snapshot(std::shared_ptr<IR::Controller> controller, const std::string& snapshot);
	void delete_hypervisor_snapshot(std::shared_ptr<IR::Controller> controller, const std::string& snapshot);
	void snapshot_create(std::shared_ptr<IR::Controller> controller);
	void snapshot_revert(std::shared_ptr<IR::Controller> controller);
	void snapshot_fast_forward();

	//both controller actions
	void print(std::shared_ptr<IR::Controller> controller, const IR::Print& action);
	void step();
	void repl_begin(std::shared_ptr<IR::Controller> controller, const IR::REPL& repl);
	void repl_end(std::shared_ptr<IR::Controller> controller, const IR::REPL& repl);
	void abort(std::shared_ptr<IR::Controller> controller, const IR::Abort& action);
	void bug(std::shared_ptr<IR::Controller> controller, const IR::Bug& action);
	void sleep(std::shared_ptr<IR::Controller> controller, const IR::Sleep& action);
	void macro_action_call(std::shared_ptr<IR::Controller> controller, const IR::MacroCall& macro_call);
	void macro_command_call(const IR::MacroCall& macro_call);

	//vm actions
	void ram(std::shared_ptr<IR::Machine> vmc, const IR::Ram& action);
	void cpu(std::shared_ptr<IR::Machine> vmc, const IR::Cpu& action);
	void battery(std::shared_ptr<IR::Machine> vmc, const IR::Battery& action);
	void charging(std::shared_ptr<IR::Machine> vmc, const IR::Charging& action);
	void lid(std::shared_ptr<IR::Machine> vmc, const IR::Lid& action);
	void start(std::shared_ptr<IR::Machine> vmc);
	void stop(std::shared_ptr<IR::Machine> vmc);
	void shutdown(std::shared_ptr<IR::Machine> vmc, const IR::Shutdown& action);
	void press_key(std::shared_ptr<IR::Machine> vmc, const IR::KeySpec& key_spec);
	void hold_key(std::shared_ptr<IR::Machine> vmc, const IR::Hold& action);
	void release_key(std::shared_ptr<IR::Machine> vmc, const IR::Release& action);
	void release_key(std::shared_ptr<IR::Machine> vmc);
	void type(std::shared_ptr<IR::Machine> vmc, const IR::Type& action);
	void wait(std::shared_ptr<IR::Machine> vmc, const IR::Wait& action);
	void check(std::shared_ptr<IR::Machine> vmc, const IR::Check& action);
	void plug(std::shared_ptr<IR::Machine> vmc, const std::string& device, const std::string& device_name, bool is_on);
	void exec(std::shared_ptr<IR::Machine> vmc, const IR::Exec& action);
	void copy(std::shared_ptr<IR::Controller> controller, const IR::Copy& action);
	bool supports_remote_files() const;
	void remote_file(std::shared_ptr<IR::Machine> vmc, const IR::RemoteFile& action, const fs::path& file, const std::string& title);
	void remote_file_too_large(const IR::RemoteFile& action, uint64_t size, uint64_t limit);
	void screenshot(std::shared_ptr<IR::Machine> controller, const IR::Screenshot& action);
	void mouse_move_click_coordinates(std::shared_ptr<IR::Machine> vmc, const IR::MouseCoordinates& coordinates);
	void mouse_move_click_selectable(std::shared_ptr<IR::Machine> vmc, const IR::MouseSelectable& selectable);
	void mouse_no_object();
	void mouse_move_click(std::shared_ptr<IR::Machine> vmc, const IR::MouseMoveClick& action);
	void mouse_hold(std::shared_ptr<IR::Machine> vmc, const IR::MouseHold& action);
	void mouse_release(std::shared_ptr<IR::Machine> vmc);
	void mouse_wheel(std::shared_ptr<IR::Machine> vmc, const IR::MouseWheel& action);
	void touch(std::shared_ptr<IR::Machine> vmc, const IR::Touch& action);

	//negotiator
	void exec_command_output(const std::string& text);

	//js
	void js_stdout(const std::string& _stdout);

	void timeout(std::shared_ptr<IR::Machine> vmc, const stb::Image<stb::RGB>& screenshot);

	std::string progress() const {
		std::stringstream ss;
		ss << "[";
		ss << std::setw(3);
		ss << std::round(current_progress());
		ss << std::setw(0);
		ss << '%' << "]";
		return ss.str();
	}


	enum style {
		regular,
		blue,
		magenta,
		yellow,
		green,
		red
	};

	void report(const std::string& message, style color, bool is_bold = false);
	void report_raw(const std::string& message, style color, bool is_bold = false);
	void report_prefix(style color, bool is_bold = false);

	void print(const std::string& message, style color, bool is_bold);
	void print_html(const std::string& message, style color, bool is_bold);
	void print_terminal(const std::string& message, style color, bool is_bold);

	std::vector<std::shared_ptr<IR::TestRun>> tests_runs;
	std::vector<std::shared_ptr<IR::Test>> up_to_date_tests;

	std::map<std::string, size_t> get_stats(IR::TestRun::ExecStatus status) const;

private:
	std::shared_ptr<IR::TestRun> current_test_run;
	size_t current_test_run_index = 0;
	size_t step_index = 0;

	float current_progress() const;

	std::chrono::system_clock::time_point start_timestamp;
	std::chrono::system_clock::time_point attempt_start_timestamp;

	bool html;
	bool disable_timestamps = false;
	bool failure_repl_mode = false;

	std::unique_ptr<ReportWriter> report_writer;
	std::unique_ptr<ReportWriterJUnit> junit_writer;
};
