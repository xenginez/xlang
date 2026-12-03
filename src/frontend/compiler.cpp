#include "compiler.h"

#include <stdexcept>

#include "ast_node.h"
#include "backend/code_generation.h"
#include "backend/escape_analysis.h"
#include "build_fingerprint.h"
#include "common/bytecode.h"
#include "common/library_version.h"
#include "common/module_file.h"
#include "common/module_interface.h"
#include "compiler_build_id.h"
#include "hir_generation.h"
#include "mir_generation.h"
#include "source_module.h"
#include "template_source.h"

namespace
{
	constexpr std::string_view fingerprint_section = "build_fingerprint";

	std::shared_ptr<x::module> cached_output(const std::filesystem::path &path, const std::vector<std::byte> &fingerprint)
	{
		std::error_code error;
		if (!std::filesystem::is_regular_file(path, error))
			return {};
		try
		{
			auto previous = x::module::load_from_memory(x::read_file(path));
			if (!previous || previous->_version != x::module_version)
				return {};
			const auto *record = static_cast<const x::module::custom_section::entry *>(nullptr);
			for (const auto &section : previous->_custom.entries)
				if (section.name == fingerprint_section)
				{
					if (record)
						return {};
					record = &section;
				}
			if (record && record->data == fingerprint)
				return previous;
		}
		catch (const std::runtime_error &)
		{
			// The output may have been removed or replaced while reading it.
		}
		return {};
	}
}

std::optional<x::compiled_module> x::compile_source(const std::filesystem::path &input,
	std::string_view display_name, const compilation &options)
{
	const auto directory = options.environment ? options.environment->directory : std::filesystem::canonical(input).parent_path();
	build_fingerprint fingerprint;
	if (options.previous_output)
	{
		fingerprint.add(XLANG_COMPILER_ID);
		fingerprint.add(options.library ? "library" : "application");
		fingerprint.add(options.entry);
		fingerprint.add(options.library_version);
		if (options.debug_information) fingerprint.add("debug_information");
		if (options.target) fingerprint.add(options.target->triple);
		fingerprint.add_path(directory);
	}
	embedded_libraries embedded;
	const auto debug_path = options.debug_information ? std::filesystem::canonical(input).generic_u8string() : std::u8string{};
	if (options.debug_information)
		display_name = {reinterpret_cast<const char *>(debug_path.data()), debug_path.size()};
	const auto sources = load_source_modules(input, display_name, embedded, options.environment,
		options.previous_output ? &fingerprint : nullptr, options.library, options.target);
	if (sources.empty())
		return {};
	compiled_module result;
	std::vector<std::byte> key;
	if (options.previous_output)
	{
		module::write_u64(key, fingerprint.value());
		if (auto cached = cached_output(*options.previous_output, key))
		{
			result.bytecode = std::move(*cached);
			result.reused = true;
		}
	}
	if (!result.reused)
	{
		const auto hir = generate_hir(sources, options.library, options.entry, directory);
		const auto mir = generate_mir(*hir);
		// Preserve aggregate locals so the debugger can inspect their values.
		if (!options.debug_information)
			eliminate_nonescaping_aggregates(*mir);
		result.bytecode = generate_bytecode(*mir, options.debug_information);
		write_library_version(result.bytecode, options.library_version);
		write_template_source(result.bytecode, sources.front().template_source);
		write_embedded_libraries(result.bytecode, embedded);
		library_version_requirements requirements;
		for (const auto &source : sources)
			for (const auto &[alias, binary] : source.binary_libraries)
				for (const auto &constraint : binary.version_requirements)
					requirements.emplace(binary.runtime_path, constraint);
		write_version_requirements(result.bytecode, requirements);
		if (options.previous_output)
			result.bytecode._custom.entries.push_back({std::string(fingerprint_section), std::move(key)});
	}
	for (const auto &source : sources)
		if (!source.remote && !source.embedded)
			result.sources.push_back(utf8_path(source.program->path()));
	for (const auto &dependency : result.bytecode._import.modules)
		result.libraries.push_back(directory / relative_module_path(result.bytecode._string.strings.at(dependency.name)));
	return result;
}

void x::validate_output(const compiled_module &artifact, const std::filesystem::path &output)
{
	const auto target = std::filesystem::weakly_canonical(output);
	const auto exists = std::filesystem::exists(target);
	const auto refers_to = [&](const auto &input) {
		return target == std::filesystem::weakly_canonical(input) ||
			(exists && std::filesystem::exists(input) && std::filesystem::equivalent(input, target));
	};
	for (const auto &source : artifact.sources)
		if (refers_to(source))
			throw std::runtime_error("output path refers to an input source file");
	for (const auto &library : artifact.libraries)
		if (refers_to(library))
			throw std::runtime_error("output path refers to an imported library module");
}

bool x::compile_file(const std::filesystem::path &input, std::string_view display_name,
	const std::optional<std::filesystem::path> &output, const compilation &options)
	{
	auto configured = options;
	configured.previous_output = output ? &*output : nullptr;
	const auto artifact = compile_source(input, display_name, configured);
	if (!artifact)
		return false;
	if (!output)
		return true;
	validate_output(*artifact, *output);
	if (!artifact->reused)
		write_module_file(*output, artifact->bytecode);
	return true;
}
