#include <CLI/CLI.hpp>

#include <format>
#include <iomanip>
#include <iostream>
#include <stdexcept>

#include "debugger.h"
#include "common/bytecode.h"
#include "common/module_file.h"
#include "common/module_interface.h"
#include "runtime/interpreter.h"
#include "runtime/loader.h"

namespace
{
	void disassemble(const x::module &mod, std::optional<std::uint32_t> selected)
	{
		const auto count = mod._function.entries.size();
		if (selected && *selected >= count)
			throw std::runtime_error("function index is out of range");
		const auto names = x::module_function_names(mod);
		const auto entry = x::module_function_record(mod, x::entry_section_name);
		const auto initializer = x::module_function_record(mod, x::module_initializer_section_name);
		std::cout << std::format("Module v{}, {} functions\n", mod._version, count);
		const auto first = selected.value_or(0);
		const auto last = selected ? static_cast<std::size_t>(*selected) + 1 : count;
		for (std::size_t index = first; index < last; ++index)
		{
			const auto &function = mod._function.entries[index];
			const auto &signature = std::get<x::module::type_section::function_type>(
				mod._type.entries.at(function.type_index).info);
			const auto &code = mod._code.entries.at(function.code_index).code;
			std::uint32_t locals;
			int offset = x::module::read_u32(code, 0, locals);
			std::cout << "fn #" << index;
			if (!names[index].empty())
				std::cout << ' ' << std::quoted(names[index]);
			if (entry == index)
				std::cout << " (entry)";
			if (initializer == index)
				std::cout << " (initializer)";
			std::cout << std::format(" params={} results={} locals={}\n", signature.params.size(),
				signature.results.size(), locals);
			while (offset < static_cast<int>(code.size()))
			{
				const auto start = offset;
				const auto instruction = x::decode_instruction(code, offset);
				std::cout << std::format("  {:04}  {}\n", start, x::format_instruction(instruction));
			}
		}
	}
}

int main(int argc, char **argv)
{
	CLI::App app{"Inspect, trace and debug xlang bytecode"};
	app.set_version_flag("--version", x::version);
	app.require_subcommand(1);
	auto *disasm = app.add_subcommand("disasm", "List the functions and instructions in a compiled module");
	std::string filename;
	std::optional<std::uint32_t> selected;
	disasm->add_option("module", filename, "Compiled module to inspect")->required();
	disasm->add_option("--function", selected, "Show only this function index");
	auto *trace = app.add_subcommand("trace", "Execute a module and trace instructions to standard error");
	trace->add_option("module", filename, "Compiled module to execute")->required();
	bool machine = false;
	auto *debug = app.add_subcommand("debug", "Start an interactive xlang debugger");
	debug->add_option("module", filename, "Compiled module to debug")->required();
	debug->add_flag("--machine", machine, "Use the machine debug protocol over standard streams");
	CLI11_PARSE(app, argc, app.ensure_utf8(argv));

	try
	{
		const auto path = x::utf8_path(filename);
		if (*trace || *debug)
		{
			const auto mod = x::load_module(path);
			const auto directory = std::filesystem::absolute(path).parent_path();
			return *debug ? debug_module(*mod, directory, machine) : x::trace_execution(*mod, std::cout, std::cerr, directory);
		}
		const auto mod = x::module::load_from_memory(x::read_file(path));
		if (!mod)
			throw std::runtime_error("invalid or truncated xlang module");
		if (mod->_version != x::module_version)
			throw std::runtime_error("unsupported xlang module version");
		disassemble(*mod, selected);
		return 0;
	}
	catch (const std::exception &error)
	{
		std::cerr << "xd: " << filename << ": " << error.what() << '\n';
		return 1;
	}
}
