#include <CLI/CLI.hpp>

#include <filesystem>
#include <iostream>

#include "common/module_file.h"
#include "frontend/compiler.h"

int main(int argc, char **argv)
{
	CLI::App app{"Compile an xlang source file and its local imports"};
	std::string input_name;
	std::string output_name;
	std::string entry;
	bool check_only = false;
	bool library = false;
	app.add_option("source", input_name, "Path to an xlang source file")->required();
	auto *output_option = app.add_option("-o,--output", output_name, "Output module path (default: source.xmod)");
	app.add_flag("--check", check_only, "Validate the source without writing a module")->excludes(output_option);
	auto *library_flag = app.add_flag("--library", library, "Compile a library module without an executable entry function");
	app.add_option("--entry", entry, "Qualified name of the application entry function")->excludes(library_flag);
	app.set_version_flag("--version", x::version);
	CLI11_PARSE(app, argc, app.ensure_utf8(argv));

	try
	{
		const auto input = x::utf8_path(input_name);
		std::optional<std::filesystem::path> output;
		if (!check_only)
		{
			output = output_name.empty() ? input : x::utf8_path(output_name);
			if (output_name.empty())
				output->replace_extension(".xmod");
		}
		return x::compile_file(input, input_name, output, {.library = library, .entry = entry}) ? 0 : 1;
	}
	catch (const std::exception &error)
	{
		std::cerr << "xc: " << error.what() << '\n';
		return 1;
	}
}
