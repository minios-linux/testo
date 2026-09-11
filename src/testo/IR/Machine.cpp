
#include "Machine.hpp"
#include "Program.hpp"
#include "../Exceptions.hpp"
#include "../backends/Environment.hpp"
#include <fmt/format.h>

namespace IR {

std::shared_ptr<::VM> Machine::vm() const {
	if (!_vm) {
		_vm = env->create_vm(config);
	}
	return _vm;
}

std::string Machine::type() const {
	return "virtual machine";
}

std::string Machine::id() const {
	return vm()->id();
}

bool Machine::is_defined() const {
	return Controller::is_defined() && vm()->is_defined();
}

bool Machine::setup_bootstrap_test() const {
	return config.value("setup_bootstrap_test", false);
}

void Machine::rebase_initial_snapshot() {
	try {
		auto opaque = vm()->rebase_snapshot("_init");
		fs::path metadata_file = get_metadata_dir() / (vm()->id() + "__init");
		set_metadata(metadata_file, "opaque", opaque);
		current_state = "_init";
	} catch (const std::exception&) {
		std::throw_with_nested(std::runtime_error("rebasing initial snapshot"));
	}
}

void Machine::create() {
	try {
		undefine();

		if (fs::exists(get_metadata_dir())) {
			if (!fs::remove_all(get_metadata_dir())) {
				throw std::runtime_error("Error deleting metadata dir " + get_metadata_dir().generic_string());
			}
		}

		vm()->install();

		auto vm_config = config;

		nlohmann::json metadata;

		if (!fs::create_directory(get_metadata_dir())) {
			throw std::runtime_error("Error creating metadata dir " + get_metadata_dir().generic_string());
		}

		vm_config.erase("src_file");

		metadata["vm_config"] = vm_config.dump();

		if (vm_config.count("iso")) {
			fs::path iso_file = vm_config.at("iso").at("source").get<std::string>();
			metadata["iso_signature"] = file_signature(iso_file);
		}

		if (vm_config.count("loader")) {
			fs::path loader_file = vm_config.at("loader").get<std::string>();
			metadata["loader_signature"] = file_signature(loader_file);
		}

		if (vm_config.count("disk")) {
			for (auto& disk: vm_config.at("disk")) {
				if (disk.count("source")) {
					std::string signature_name = std::string("disk_signature@") + disk.at("name").get<std::string>();
					metadata[signature_name] = file_signature(disk.at("source").get<std::string>());
				}
			}
		}

		write_metadata_file(main_file(), metadata);
	} catch (const std::exception& error) {
		std::throw_with_nested(std::runtime_error("creating vm"));
	}
}

void Machine::undefine() {
	try {
		if (vm()->is_defined() && vm()->state() != VmState::Stopped) {
			vm()->stop();
		}

		vm()->remove_disks();

		if (vm()->is_defined()) {
			vm()->undefine();
		}

		auto metadata_dir = get_metadata_dir();
		if (fs::exists(metadata_dir)) {
			if (!fs::remove_all(metadata_dir)) {
				throw std::runtime_error("Error deleting metadata dir " + metadata_dir.generic_string());
			}
		}
	} catch (const std::exception& error) {
		std::throw_with_nested(std::runtime_error("undefining vm controller"));
	}
}

bool Machine::is_nic_plugged(const std::string& nic) {
	return vm()->is_nic_plugged(nic);
}

void Machine::plug_nic(const std::string& nic) {
	try {
		vm()->plug_nic(nic);
	} catch (const std::exception& error) {
		std::throw_with_nested(std::runtime_error("plugging nic " + nic));
	}
}

void Machine::unplug_nic(const std::string& nic) {
	try {
		vm()->unplug_nic(nic);
	} catch (const std::exception& error) {
		std::throw_with_nested(std::runtime_error("unplugging nic " + nic));
	}
}

bool Machine::is_link_plugged(const std::string& nic) {
	try {
		if (!vm()->is_nic_plugged(nic)) {
			throw std::runtime_error("Internal error: nic " + nic + " is not plugged");
		}
		return vm()->is_link_plugged(nic);
	} catch (const std::exception& error) {
		std::throw_with_nested(std::runtime_error("checking link is plugged: " + nic));
	}

}

void Machine::plug_link(const std::string& nic) {
	try {
		if (!vm()->is_nic_plugged(nic)) {
			throw std::runtime_error("Internal error: nic " + nic + " is not plugged");
		}
		vm()->set_link(nic, true);
	} catch (const std::exception& error) {
		std::throw_with_nested(std::runtime_error("Plugging link: " + nic));
	}
}

void Machine::unplug_link(const std::string& nic) {
	try {
		if (!vm()->is_nic_plugged(nic)) {
			throw std::runtime_error("Internal error: nic " + nic + " is not plugged");
		}
		vm()->set_link(nic, false);
	} catch (const std::exception& error) {
		std::throw_with_nested(std::runtime_error("Plugging link: " + nic));
	}
}

void Machine::create_snapshot(const std::string& snapshot, const std::string& cksum, bool hypervisor_snapshot_needed)
{
	try {
		if (hypervisor_snapshot_needed && vm()->is_flash_plugged(nullptr)) {
			throw std::runtime_error("Can't take hypervisor snapshot with a flash drive plugged in. Please unplug the flash drive before the end of the test");
		}

		if (hypervisor_snapshot_needed && vm()->is_hostdev_plugged()) {
			throw std::runtime_error("Can't take hypervisor snapshot with a hostdev plugged in. Please unplug all plugged hostdevs before the end of the test");
		}

		if (current_held_mouse_button != MouseButton::None) {
			throw std::runtime_error("There is some mouse button held down. Please release it before the end of test");
		}

		if (current_held_keyboard_buttons.size()) {
			throw std::runtime_error("There are some keyboard buttons held down. Please release them before the end of test");
		}

		if (has_snapshot(snapshot)) {
			if (get_snapshot_cksum(snapshot) == cksum) {
				if (hypervisor_snapshot_needed && !has_hypervisor_snapshot(snapshot)) {
					set_metadata("opaque", vm()->make_snapshot(snapshot));
				}
				return;
			}
			delete_snapshot_with_children(snapshot);
		}

		//1) Let's try and create the actual snapshot. If we fail then no additional work

		nlohmann::json opaque = nlohmann::json::object();
		if (hypervisor_snapshot_needed) {
			opaque = vm()->make_snapshot(snapshot);
		}

		//Where to store new metadata file?
		fs::path metadata_file = get_metadata_dir();
		metadata_file /= vm()->id() + "_" + snapshot;

		nlohmann::json metadata;
		metadata["cksum"] = cksum;
		metadata["children"] = nlohmann::json::array();
		metadata["parent"] = current_state;
		metadata["opaque"] = opaque;
		metadata["metadata_version"] = TESTO_CURRENT_METADATA_VERSION;
		metadata["vars"] = *vars;

		write_metadata_file(metadata_file, metadata);

		//link parent to a child
		if (current_state.length()) {
			fs::path parent_metadata_file = get_metadata_dir();
			parent_metadata_file /= vm()->id() + "_" + current_state;
			auto parent_metadata = read_metadata_file(parent_metadata_file);
			parent_metadata.at("children").push_back(snapshot);
			write_metadata_file(parent_metadata_file, parent_metadata);
		}
	} catch (const std::exception& error) {
		std::throw_with_nested(std::runtime_error("creating snapshot " + snapshot));
	}
}

void Machine::restore_snapshot(const std::string& snapshot) {
	fs::path metadata_file = get_metadata_dir();
	metadata_file /= vm()->id() + "_" + snapshot;

	auto metadata = read_metadata_file(metadata_file);

	vm()->rollback(snapshot, metadata.at("opaque"));
	if (metadata.count("vars")) {
		*vars = metadata.at("vars").get<std::map<std::string, std::string>>();
	}
	current_state = snapshot;
}

bool Machine::has_hypervisor_snapshot(const std::string& snapshot) {
	return vm()->has_snapshot(snapshot);
}
void Machine::delete_hypervisor_snapshot(const std::string& snapshot) {
	vm()->delete_snapshot(snapshot, true);
}

void Machine::delete_snapshot_with_children(const std::string& snapshot)
{
	try {
		//This thins needs to be recursive
		//I guess... go through the children and call recursively on them
		fs::path metadata_file = get_metadata_dir();
		metadata_file /= vm()->id() + "_" + snapshot;

		auto metadata = read_metadata_file(metadata_file);

		for (auto& child: metadata.at("children")) {
			delete_snapshot_with_children(child.get<std::string>());
		}

		//Now we're at the bottom of the hierarchy
		//Delete the hypervisor child if we have one

		if (vm()->has_snapshot(snapshot)) {
			vm()->delete_snapshot(snapshot, false);
		}

		//Ok, now we need to get our parent
		auto parent = metadata.at("parent").get<std::string>();

		//Unlink the parent
		if (parent.length()) {
			fs::path parent_metadata_file = get_metadata_dir();
			parent_metadata_file /= vm()->id() + "_" + parent;
			try {
				auto parent_metadata = read_metadata_file(parent_metadata_file);
				auto& children = parent_metadata.at("children");

				for (auto it = children.begin(); it != children.end(); ++it) {
					if (it.value() == snapshot) {
						children.erase(it);
						break;
					}
				}
				write_metadata_file(parent_metadata_file, parent_metadata);
			} catch (const std::exception& error) {
				std::cerr << "WARNING: something wrong with file " << parent_metadata_file.generic_string() << std::endl;
			}
		}

		//Now we can delete the metadata file
		if (!fs::remove(metadata_file)) {
			throw std::runtime_error("Error deleting metadata file " + metadata_file.generic_string());
		}

	} catch (const std::exception& error) {
		std::throw_with_nested(std::runtime_error("deleting snapshot " + snapshot));
	}
}

bool Machine::check_config_relevance() {
	auto old_config = read_config_from_metadata(main_file());
	auto new_config = config;
	//So....

	//1)Check if both have or don't have nics

	auto old_nics = old_config.value("nic", nlohmann::json::array());
	auto new_nics = new_config.value("nic", nlohmann::json::array());

	if (old_nics.size() != new_nics.size()) {
		return false;
	}

	if (!std::is_permutation(old_nics.begin(), old_nics.end(), new_nics.begin())) {
		return false;
	}

	if (new_config.count("loader")) {
		if (!has_key("loader_signature")) {
			return false;
		}

		fs::path loader_file = new_config.at("loader").get<std::string>();
		if (file_signature(loader_file) != get_metadata("loader_signature")) {
			return false;
		}
	}

	if (new_config.count("iso")) {
		if (!has_key("iso_signature")) {
			return false;
		}

		fs::path iso_file = new_config.at("iso").at("source").get<std::string>();
		if (file_signature(iso_file) != get_metadata("iso_signature")) {
			return false;
		}
	}

	//So... check the disks...
	//We are not sure about anything...

	//So for every disk in new config
	//check signature if we could

	if (new_config.count("disk")) {
		for (auto& disk: new_config.at("disk")) {
			if (disk.count("source")) {
				//Let's check we even have the metadata
				std::string signature_name = std::string("disk_signature@") + disk.at("name").get<std::string>();
				if (!has_key(signature_name)) {
					return false;
				}

				if (file_signature(disk.at("source").get<std::string>()) != get_metadata(signature_name)) {
					return false;
				}
			}
		}
	}

	new_config.erase("nic");
	old_config.erase("nic");

	new_config.erase("src_file");
	//old_config already doesn't have the src_file

	return old_config == new_config;
}

fs::path Machine::get_metadata_dir() const {
	return env->vm_metadata_dir() / id();
}

void Machine::hold(KeyboardButton button) {
	auto it = std::find(current_held_keyboard_buttons.begin(), current_held_keyboard_buttons.end(), button);
	if (it != current_held_keyboard_buttons.end()) {
		throw std::runtime_error("You can't hold an already held button: " + ToString(button));
	}
	vm()->hold(button);
	current_held_keyboard_buttons.push_back(button);
}

void Machine::release(KeyboardButton button) {
	auto it = std::find(current_held_keyboard_buttons.begin(), current_held_keyboard_buttons.end(), button);
	if (it == current_held_keyboard_buttons.end()) {
		throw std::runtime_error("You can't release a button that's not held: " + ToString(button));
	}
	vm()->release(button);
	current_held_keyboard_buttons.erase(it);
}

void Machine::release() {
	if (!current_held_keyboard_buttons.size()) {
		throw std::runtime_error("There is no held buttons to release");
	}
	auto copy = current_held_keyboard_buttons;
	for (auto it = copy.rbegin(); it != copy.rend(); ++it) {
		release(*it);
	}
}

void Machine::mouse_hold(MouseButton button) {
	if (current_held_mouse_button != MouseButton::None) {
		throw std::runtime_error("Can't hold a mouse button: there is an already held mouse button");
	}

	vm()->mouse_hold(button);
	current_held_mouse_button = button;
}

void Machine::mouse_release() {
	if (current_held_mouse_button == MouseButton::None) {
		throw std::runtime_error("Can't release any mouse button: there is no held mouse buttons");
	}

	vm()->mouse_release(current_held_mouse_button);
	current_held_mouse_button = MouseButton::None;
}

void Machine::validate_config() {
	// This method intentionally normalizes the shared IR/runtime config (for
	// example, canonicalizing host paths). Making it const requires splitting
	// those configuration models rather than changing validation semantics.

	if (config.count("iso")) {
		if (!config.at("iso").is_object() || !config.at("iso").count("source") || !config.at("iso").at("source").is_string()) {
			throw std::runtime_error("ISO attribute block requires a string 'source' attribute");
		}

		fs::path iso_file = config.at("iso").at("source").get<std::string>();
		if (iso_file.is_relative()) {
			fs::path src_file(config.at("src_file").get<std::string>());
			iso_file = src_file.parent_path() / iso_file;
		}

		if (!fs::exists(iso_file)) {
			throw std::runtime_error(fmt::format("Target iso file \"{}\" does not exist", iso_file.generic_string()));
		}

		config["iso"]["source"] = fs::canonical(iso_file).generic_string();

		if (config.at("iso").count("boot_order")) {
			int boot_order = config.at("iso").at("boot_order");
			if (boot_order < 1 || boot_order > 1000) {
				throw std::runtime_error("ISO: boot order number must be between 1 and 1000 inclusive");
			}
		}
	}

	if (config.count("loader")) {
		fs::path loader_file = config.at("loader").get<std::string>();
		if (loader_file.is_relative()) {
			fs::path src_file(config.at("src_file").get<std::string>());
			loader_file = src_file.parent_path() / loader_file;
		}

		if (!fs::exists(loader_file)) {
			throw std::runtime_error(fmt::format("Target loader file \"{}\" does not exist", loader_file.generic_string()));
		}

		loader_file = fs::canonical(loader_file);

		config["loader"] = loader_file.generic_string();
	}

#ifdef __aarch64__
	if (config.count("nvram")) {
		if (!config.at("nvram").count("source")) {
			throw std::runtime_error("You need to specify a \"source\" attribute for nvram");
		}

		fs::path nvram_file = config.at("nvram").at("source").get<std::string>();
		if (nvram_file.is_relative()) {
			fs::path src_file(config.at("src_file").get<std::string>());
			nvram_file = src_file.parent_path() / nvram_file;
		}

		if (!fs::exists(nvram_file)) {
			throw std::runtime_error(fmt::format("Target nvram file \"{}\" does not exist", nvram_file.generic_string()));
		}

		nvram_file = fs::canonical(nvram_file);

		config["nvram"]["source"] = nvram_file.generic_string();
	}
#endif

	if (config.count("battery")) {
		if (config.at("battery").is_string()) {
			const auto text = config.at("battery").get<std::string>();
			size_t used = 0; int value = 0;
			try { value = std::stoi(text, &used); } catch (...) { throw std::runtime_error("Unsupported value for \"battery\" attribute"); }
			if (used != text.size()) throw std::runtime_error("Unsupported value for \"battery\" attribute");
			config["battery"] = value;
		}
		if (!config.at("battery").is_number_integer() || config.at("battery").get<int>() < 0 || config.at("battery").get<int>() > 100)
			throw std::runtime_error("Unsupported value for \"battery\" attribute: expected 0..100");
	}
	for (const char* key: {"charging", "lid"}) if (config.count(key) && !config.at(key).is_string())
		throw std::runtime_error(std::string("Attribute \"") + key + "\" must be a string");
	if (config.count("charging") && config.at("charging") != "on" && config.at("charging") != "off")
		throw std::runtime_error("Unsupported value for \"charging\" attribute: expected \"on\" or \"off\"");
	if (config.count("lid") && config.at("lid") != "open" && config.at("lid") != "close")
		throw std::runtime_error("Unsupported value for \"lid\" attribute: expected \"open\" or \"close\"");

	if (config.count("disk")) {
		auto& disks = config.at("disk");

		for (auto& disk: disks) {
			if (disk.count("source")) {
				fs::path source_file = disk.at("source").get<std::string>();
				if (source_file.is_relative()) {
					fs::path src_file(config.at("src_file").get<std::string>());
					source_file = src_file.parent_path() / source_file;
				}

				if (!fs::exists(source_file)) {
					throw std::runtime_error(fmt::format("Source disk image \"{}\" does not exist", source_file.generic_string()));
				}

				source_file = fs::canonical(source_file);
				disk["source"] = source_file;
			}
		}
	}

	if (!config.count("name")) {
		throw std::runtime_error("Field \"name\" is not specified");
	}

	if (!config.count("ram")) {
		throw std::runtime_error("Field \"ram\" is not specified");
	}

	if (!config.count("cpus")) {
		throw std::runtime_error("Field \"cpu\" is not specified");
	}

	if (!config.count("ram_max")) {
		config["ram_max"] = config.at("ram");
	}
	if (config.at("ram_max").get<size_t>() < config.at("ram").get<size_t>()) {
		throw std::runtime_error("ram_max value must be equal or greater than ram");
	}

	int cpus = config.at("cpus");
	if (cpus < 1 || cpus > 1000) {
		throw std::runtime_error("CPUs number must be a positive interger and less than 1000 inclusive");
	}
	if (!config.count("cpus_max")) {
		config["cpus_max"] = cpus;
	}
	int cpus_max = config.at("cpus_max");
	if (cpus_max < 1 || cpus_max > 1000) {
		throw std::runtime_error("cpus_max number must be a positive interger and less than 1000 inclusive");
	}
	if (cpus_max < cpus) {
		throw std::runtime_error("cpus_max value must be equal or greater than cpus");
	}

	if (!config.count("disk")) {
		throw std::runtime_error("You must specify at least 1 disk");
	}

	if (config.count("disk")) {
		auto& disks = config.at("disk");

		for (auto& disk: disks) {
			if (!(disk.count("size") ^ disk.count("source"))) {
				throw std::runtime_error(fmt::format("Either field \"size\" or \"source\" must be specified for the disk \"{}\"",
					disk.at("name").get<std::string>()));
			}
			if (!disk.count("bus")) {
				disk["bus"] = IR::program->resolve_top_level_param("TESTO_DISK_DEFAULT_BUS");
			}
			std::string bus = disk.at("bus");
			if ((bus != "ide") && (bus != "scsi")) {
				throw std::runtime_error(fmt::format("Unsupported disk bus: " + bus));
			}
			if (disk.count("boot_order")) {
				int boot_order = disk.at("boot_order");
				if (boot_order < 1 || boot_order > 1000) {
					throw std::runtime_error(fmt::format("Disk {}: boot order number must be a positive interger and less than 1000 inclusive", disk.at("name").get<std::string>()));
				}
			}
		}
	}

	if (config.count("shared_folder")) {
		auto shared_folders = config.at("shared_folder");

		for (auto& shared_folder: shared_folders) {
			if (!shared_folder.count("host_path")) {
				throw std::runtime_error(fmt::format("Shared folder {} error: field \"host_path\" is not specified",
					shared_folder.at("name").get<std::string>()));
			}
			fs::path host_path = shared_folder.at("host_path").get<std::string>();
			if (host_path.is_relative()) {
				fs::path src_file(config.at("src_file").get<std::string>());
				host_path = src_file.parent_path() / host_path;
			}
			if (!fs::exists(host_path)) {
				throw std::runtime_error(fmt::format("Shared folder {} error: path \"{}\" does not exist on the host",
					shared_folder.at("name").get<std::string>(), host_path.generic_string()));
			}
			if (!fs::is_directory(host_path)) {
				throw std::runtime_error(fmt::format("Shared folder {} error: path \"{}\" is not a folder",
					shared_folder.at("name").get<std::string>(), host_path.generic_string()));
			}
		}
	}

	if (config.count("nic")) {
		auto nics = config.at("nic");
		for (auto& nic: nics) {
			const bool attached_to = nic.count("attached_to");
			const bool attached_to_dev = nic.count("attached_to_dev");
			const bool attached_to_br = nic.count("attached_to_br");

			if (!attached_to && !attached_to_dev && !attached_to_br) {
				throw std::runtime_error(fmt::format("Neither \"attached_to\" nor \"attached_to_dev\" or \"attached_to_br\" is specified for the nic \"{}\"",
					nic.at("name").get<std::string>()));
			}

			if (attached_to && attached_to_dev) {
				throw std::runtime_error(fmt::format("Can't specify both \"attached_to\" and \"attached_to_dev\" for the same nic \"{}\"",
					nic.at("name").get<std::string>()));
			}
			if (attached_to && attached_to_br) {
				throw std::runtime_error(fmt::format("Can't specify both \"attached_to\" and \"attached_to_br\" for the same nic \"{}\"",
					nic.at("name").get<std::string>()));
			}
			if (attached_to_dev && attached_to_br) {
				throw std::runtime_error(fmt::format("Can't specify both \"attached_to_dev\" and \"attached_to_br\" for the same nic \"{}\"",
					nic.at("name").get<std::string>()));
			}

			if (nic.count("mac")) {
				std::string mac = nic.at("mac").get<std::string>();
				if (!is_mac_correct(mac)) {
					throw std::runtime_error(fmt::format("Incorrect mac address: \"{}\"", mac));
				}
			}

			if (nic.count("boot_order")) {
				int boot_order = nic.at("boot_order");
				if (boot_order < 1 || boot_order > 1000) {
					throw std::runtime_error(fmt::format("Nic {}: boot order number must be a positive interger and less than 1000 inclusive", nic.at("name").get<std::string>()));
				}
			}
		}
	}

	if (config.count("video")) {
		auto videos = config.at("video");

		if (videos.size() > 1) {
			throw std::runtime_error("Multiple video devices are not supported at the moment");
		}
	}

	int boot_order_counter = 0;
	if (config.count("iso") && config.at("iso").count("boot_order")) {
		++boot_order_counter;
	}
	if (config.count("disk")) {
		for (const auto& disk: config.at("disk")) {
			if (disk.count("boot_order")) {
				++boot_order_counter;
			}
		}
	}
	if (config.count("nic")) {
		for (const auto& nic: config.at("nic")) {
			if (nic.count("boot_order")) {
				++boot_order_counter;
			}
		}
	}
	config["boot_order_counter"] = boot_order_counter;
	config["spice_multiple_clients"] =
		IR::program->resolve_top_level_param("TESTO_SPICE_MULTIPLE_CLIENTS") == "yes";
	config["test_spec"] = "";

	env->validate_vm_config(config);
}

const stb::Image<stb::RGB>& Machine::make_new_screenshot() {
	_last_screenshot = vm()->screenshot();
	return _last_screenshot;
}

const stb::Image<stb::RGB>& Machine::get_last_screenshot() const {
	return _last_screenshot;
}

std::shared_ptr<VarMap> Machine::get_vars() const {
	return vars;
}

void Machine::set_var(const std::string& var_name, const std::string& var_value) {
	(*vars)[var_name] = var_value;
}

nlohmann::json Machine::read_config_from_metadata(const fs::path& metadata_file) {
	return nlohmann::json::parse(get_metadata(metadata_file, "vm_config").get<std::string>());
}

}
