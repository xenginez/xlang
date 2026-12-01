#include <CLI/CLI.hpp>

#include <filesystem>
#include <iostream>

#include "common/module_file.h"
#include "frontend/compiler.h"
#include "runtime/jit_compiler.h"
#include "runtime/loader.h"

int main(int argc, char **argv)
{
	CLI::App app{"Compile an xlang source file and its imports"};
	std::string input_name;
	std::string output_name;
	std::string entry;
	std::string library_version;
	std::string target_name;
	bool check_only = false;
	bool library = false;
	bool aot = false;
	bool with_vm = false;
	bool debug_information = false;
	app.add_option("source", input_name, "Path to an xlang source file")->required();
	auto *output_option = app.add_option("-o,--output", output_name, "Output module path (default: source.xmod)");
	auto *check = app.add_flag("--check", check_only, "Validate the source without writing a module")->excludes(output_option);
	auto *library_flag = app.add_flag("--library", library, "Compile a library module without an executable entry function");
	app.add_option("--library-version", library_version, "Version recorded in the library module")->needs(library_flag);
	app.add_option("--entry", entry, "Qualified name of the application entry function")->excludes(library_flag);
	auto *native_flag = app.add_flag("--aot", aot, "Emit a native object file for the system linker")
		->excludes(check)->excludes(library_flag);
	app.add_flag("--debug", debug_information, "Record source locations in the bytecode module")->excludes(check)->excludes(native_flag);
	app.add_flag("--with-vm", with_vm, "Embed the linked bytecode for VM execution")->needs(native_flag);
	app.add_option("--target", target_name, "LLVM target triple for native output")->needs(native_flag);
	app.set_version_flag("--version", x::version);
	CLI11_PARSE(app, argc, app.ensure_utf8(argv));

	try
	{
		const auto input = x::utf8_path(input_name);
		const auto target = target_name.empty() ? std::optional<x::compile_target>{} : x::select_compile_target(target_name);
		std::optional<std::filesystem::path> output;
		if (!check_only)
		{
			output = output_name.empty() ? input : x::utf8_path(output_name);
			if (output_name.empty())
			{
#ifdef _WIN32
				const auto native_extension = ".obj";
#else
				const auto native_extension = ".o";
#endif
				output->replace_extension(target ? target->object_extension() : aot ? native_extension : ".xmod");
			}
		}
		if (aot)
		{
			auto artifact = x::compile_source(input, input_name, {.entry = entry, .target = target ? &*target : nullptr});
			if (!artifact)
				return 1;
			std::shared_ptr<x::module> linked;
			if (!artifact->bytecode._import.modules.empty())
			{
				auto origin = std::filesystem::canonical(input);
				origin.replace_extension(".xmod");
				linked = x::load_module(x::module::save_to_memory(artifact->bytecode), origin, &artifact->libraries);
			}
			x::validate_output(*artifact, *output);
			x::write_file_atomically(*output, x::emit_native_object(linked ? *linked : artifact->bytecode,
				target ? std::string_view(target->triple) : std::string_view{}, with_vm));
			return 0;
		}
		return x::compile_file(input, input_name, output, {.library = library, .entry = entry, .library_version = library_version,
			.debug_information = debug_information}) ? 0 : 1;
	}
	catch (const std::exception &error)
	{
		std::cerr << "xc: " << error.what() << '\n';
		return 1;
	}
}
