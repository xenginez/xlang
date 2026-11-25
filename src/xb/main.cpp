#include <CLI/CLI.hpp>

#include <iostream>

#include "common/module_file.h"
#include "project.h"

int main(int argc, char **argv)
{
	CLI::App app{"Build an xlang project"};
	app.require_subcommand(1);
	app.set_version_flag("--version", x::version);
	std::string manifest = "xlang.xproj";
	std::string target;
	bool native = false;
	auto *build = app.add_subcommand("build", "Compile the project");
	auto *check = app.add_subcommand("check", "Validate the project and source without writing a module");
	build->add_option("project", manifest, "Project manifest (default: xlang.xproj)");
	auto *native_flag = build->add_flag("--aot", native, "Emit a native object for the project and its dependencies");
	build->add_option("--target", target, "LLVM target triple for native output")->needs(native_flag);
	check->add_option("project", manifest, "Project manifest (default: xlang.xproj)");
	CLI11_PARSE(app, argc, app.ensure_utf8(argv));

	try
	{
		const auto project = x::build_project(x::utf8_path(manifest), static_cast<bool>(*check), native, target);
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
