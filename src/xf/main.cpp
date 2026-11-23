#include <CLI/CLI.hpp>

#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#endif

#include "common/module_file.h"
#include "formatter.h"

int main(int argc, char **argv)
{
	CLI::App app{"Format xlang source"};
	app.set_version_flag("--version", x::version);
	std::string filename;
	bool check = false;
	bool write = false;
	app.add_option("file", filename, "Source file to format")->required();
	auto *check_flag = app.add_flag("--check", check, "Report formatting differences without writing");
	app.add_flag("-w,--write", write, "Write the formatted source to the file")->excludes(check_flag);
	CLI11_PARSE(app, argc, app.ensure_utf8(argv));

	try
	{
		const auto file = x::utf8_path(filename);
		const auto bytes = x::read_file(file);
		const std::string_view source(bytes.empty() ? "" : reinterpret_cast<const char *>(bytes.data()), bytes.size());
		const auto formatted = x::format_source(filename, source);
		if (check)
		{
			if (formatted == source)
				return 0;
			std::cerr << filename << ": formatting required\n";
			return 1;
		}
		if (write)
		{
			if (formatted != source)
				x::write_file_atomically(std::filesystem::canonical(file), std::as_bytes(std::span(formatted)));
		}
		else
		{
#ifdef _WIN32
			if (_setmode(_fileno(stdout), _O_BINARY) == -1)
				throw std::runtime_error("cannot set binary standard output");
#endif
			std::cout << formatted;
			if (!std::cout)
				throw std::runtime_error("cannot write formatted source");
		}
		return 0;
	}
	catch (const std::exception &error)
	{
		std::cerr << "xf: " << error.what() << '\n';
		return 2;
	}
}
