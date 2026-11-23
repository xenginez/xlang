#include "compiler.h"

#include <stdexcept>

#include "ast_node.h"
#include "backend/code_generation.h"
#include "common/module_file.h"
#include "common/module_interface.h"
#include "hir_generation.h"
#include "mir_generation.h"
#include "source_module.h"

bool x::compile_file(const std::filesystem::path &input, std::string_view display_name,
	const std::optional<std::filesystem::path> &output, const compilation &options)
{
	const auto sources = load_source_modules(input, display_name);
	if (sources.empty())
		return false;
	const auto hir = generate_hir(sources, options.library, options.entry);
	const auto mir = generate_mir(*hir);
	const auto mod = generate_bytecode(*mir);
	if (!output)
		return true;
	if (std::filesystem::exists(*output))
	{
		for (const auto &source : sources)
			if (std::filesystem::equivalent(utf8_path(source.program->path()), *output))
				throw std::runtime_error("output path refers to an input source file");
		const auto source_directory = std::filesystem::canonical(input).parent_path();
		for (const auto &dependency : mod._import.modules)
		{
			const auto library = source_directory / relative_module_path(mod._string.strings.at(dependency.name));
			if (std::filesystem::exists(library) && std::filesystem::equivalent(library, *output))
				throw std::runtime_error("output path refers to an imported library module");
		}
	}
	if (options.create_output_directory && !output->parent_path().empty())
		std::filesystem::create_directories(output->parent_path());
	write_module_file(*output, mod);
	return true;
}
