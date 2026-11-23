#include <CLI/CLI.hpp>

#include <filesystem>
#include <iostream>

#include "../backend/code_generation.h"
#include "ast_node.h"
#include "common/module_file.h"
#include "hir_generation.h"
#include "mir_generation.h"
#include "source_module.h"

int main(int argc, char **argv)
{
	CLI::App app{"Compile an xlang source file and its local imports"};
	std::string input_name;
	std::string output_name;
	bool check_only = false;
	bool library = false;
	app.add_option("source", input_name, "Path to an xlang source file")->required();
	auto *output_option = app.add_option("-o,--output", output_name, "Output module path (default: source.xmod)");
	app.add_flag("--check", check_only, "Validate the source without writing a module")->excludes(output_option);
	app.add_flag("--library", library, "Compile a library module without an executable entry function");
	app.set_version_flag("--version", x::version);
	CLI11_PARSE(app, argc, app.ensure_utf8(argv));

	try
	{
		const auto input = x::utf8_path(input_name);
		const auto sources = x::load_source_modules(input, input_name);
		if (sources.empty())
			return 1;

		const auto hir = x::generate_hir(sources, library);
		const auto mir = x::generate_mir(*hir);
		const auto mod = x::generate_bytecode(*mir);
		if (check_only)
			return 0;

		auto output = input;
		if (output_name.empty())
			output.replace_extension(".xmod");
		else
			output = x::utf8_path(output_name);
		if (std::filesystem::exists(output))
		{
			for (const auto &source : sources)
				if (std::filesystem::equivalent(x::utf8_path(source.program->path()), output))
					throw std::runtime_error("output path refers to an input source file");
			const auto source_directory = std::filesystem::canonical(input).parent_path();
			for (const auto &dependency : mod._import.modules)
			{
				const auto library = source_directory / x::relative_module_path(mod._string.strings.at(dependency.name));
				if (std::filesystem::exists(library) && std::filesystem::equivalent(library, output))
					throw std::runtime_error("output path refers to an imported library module");
			}
		}
		x::write_module_file(output, mod);
		return 0;
	}
	catch (const std::exception &error)
	{
		std::cerr << "xc: " << error.what() << '\n';
		return 1;
	}
}
