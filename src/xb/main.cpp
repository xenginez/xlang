#include <CLI/CLI.hpp>

#include <iostream>

#include "common/module_file.h"
#include "frontend/compiler.h"
#include "project.h"

int main(int argc, char **argv)
{
	CLI::App app{"Build an xlang project"};
	app.require_subcommand(1);
	app.set_version_flag("--version", x::version);
	std::string manifest = "xlang.xproj";
	auto *build = app.add_subcommand("build", "Compile the project to a .xmod file");
	auto *check = app.add_subcommand("check", "Validate the project and source without writing a module");
	build->add_option("project", manifest, "Project manifest (default: xlang.xproj)");
	check->add_option("project", manifest, "Project manifest (default: xlang.xproj)");
	CLI11_PARSE(app, argc, app.ensure_utf8(argv));

	try
	{
		const auto project = x::load_project(x::utf8_path(manifest), manifest);
		const auto input = project.input.generic_u8string();
		const auto output = *build ? std::optional(project.output) : std::nullopt;
		if (!x::compile_file(project.input, std::string(input.begin(), input.end()), output,
			{.library = project.library, .entry = project.entry, .create_output_directory = true}))
			return 1;
		if (*build)
		{
			const auto path = project.output.generic_u8string();
			std::cout << "Built " << project.name;
			if (!project.version.empty())
				std::cout << ' ' << project.version;
			std::cout << " -> " << std::string(path.begin(), path.end()) << '\n';
		}
		return 0;
	}
	catch (const std::exception &error)
	{
		std::cerr << "xb: " << manifest << ": " << error.what() << '\n';
		return 1;
	}
}
