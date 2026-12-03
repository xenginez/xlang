#pragma once

#include <format>
#include <stdexcept>
#include <string>
#include <string_view>

namespace x
{
	struct source_diagnostic : std::runtime_error
	{
		source_diagnostic(std::string_view path, std::size_t line, std::size_t column, std::string_view message)
			: std::runtime_error(std::format("{}({}:{}): {}", path, line, column, message)),
			  path(path), line(line), column(column), message(message) {}

		std::string path;
		std::size_t line;
		std::size_t column;
		std::string message;
	};
}
