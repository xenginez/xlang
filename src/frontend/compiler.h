#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "common/module.h"
#include "common/compile_target.h"

namespace x
{
	struct package_module
	{
		std::filesystem::path file;
		const module *compiled = nullptr;
		std::string version;
		std::string url;
		std::string hash;
	};

	struct module_environment
	{
		std::filesystem::path directory;
		std::map<std::string, package_module> packages;
		std::map<std::filesystem::path, const module *> artifacts;
		std::filesystem::path source_boundary;
		std::function<void(std::string_view kind, std::string_view location, std::string_view identity)> record_dependency;
	};

	struct compilation
	{
		bool library = false;
		std::string_view entry;
		const module_environment *environment = nullptr;
		const std::filesystem::path *previous_output = nullptr;
		std::string_view library_version;
		const compile_target *target = nullptr;
		bool debug_information = false;
	};

	struct compiled_module
	{
		x::module bytecode;
		std::vector<std::filesystem::path> sources;
		std::vector<std::filesystem::path> libraries;
		bool reused = false;
	};

	std::optional<compiled_module> compile_source(const std::filesystem::path &input,
		std::string_view display_name, const compilation &options);
	void validate_output(const compiled_module &artifact, const std::filesystem::path &output);

	// A missing output requests a check without writing an artifact.
	bool compile_file(const std::filesystem::path &input, std::string_view display_name,
		const std::optional<std::filesystem::path> &output, const compilation &options);
}
