#include "compiler.h"

#include <stdexcept>

#include "ast_node.h"
#include "backend/code_generation.h"
#include "common/module_file.h"
#include "common/module_interface.h"
#include "hir_generation.h"
#include "mir_generation.h"
#include "source_module.h"

std::optional<x::compiled_module> x::compile_source(const std::filesystem::path &input,
	std::string_view display_name, const compilation &options)
{
	const auto directory = options.environment ? options.environment->directory : std::filesystem::canonical(input).parent_path();
	const auto sources = load_source_modules(input, display_name, options.environment);
	if (sources.empty())
		return {};
	const auto hir = generate_hir(sources, options.library, options.entry, directory);
	const auto mir = generate_mir(*hir);
	compiled_module result{generate_bytecode(*mir)};
	for (const auto &source : sources)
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
	const auto artifact = compile_source(input, display_name, options);
	if (!artifact)
		return false;
	if (!output)
		return true;
	validate_output(*artifact, *output);
	write_module_file(*output, artifact->bytecode);
	return true;
}
