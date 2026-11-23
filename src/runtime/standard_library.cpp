#include "standard_library.h"

#include <cmath>
#include <iostream>
#include <stdexcept>

#include "common/module.h"
#include "standard_regex.h"

namespace
{
	double finite(double result)
	{
		if (!std::isfinite(result))
			throw std::runtime_error("numeric result is outside the finite float64 domain");
		return result;
	}
}

x::standard_value x::standard_library::invoke(standard_function function, std::span<const standard_value> arguments)
{
	using fn = standard_function;
	const auto text = [&](std::size_t index) -> const std::string & { return std::get<std::string>(arguments[index]); };
	const auto number = [&](std::size_t index) { return std::get<double>(arguments[index]); };
	switch (function)
	{
	case fn::print: case fn::println:
		_output << text(0);
		if (function == fn::println)
			_output << '\n';
		if (!_output)
			throw std::runtime_error("cannot write standard output");
		return {};
	case fn::read_line:
	{
		std::string line;
		for (char ch; std::cin.get(ch);)
		{
			if (ch == '\n')
			{
				if (!line.empty() && line.back() == '\r')
					line.pop_back();
				return line;
			}
			if (line.size() == module::max_file_size)
				throw std::runtime_error("input line exceeds 16 MiB");
			line.push_back(ch);
		}
		if (!std::cin.eof() || line.empty())
			throw std::runtime_error("end of standard input");
		return line;
	}
	case fn::to_bytes:
	{
		const auto bytes = std::as_bytes(std::span(text(0)));
		return std::vector<std::byte>(bytes.begin(), bytes.end());
	}
	case fn::from_bytes:
	{
		const auto &bytes = std::get<std::vector<std::byte>>(arguments[0]);
		return bytes.empty() ? std::string{} : std::string(reinterpret_cast<const char *>(bytes.data()), bytes.size());
	}
	case fn::sqrt: return finite(std::sqrt(number(0)));
	case fn::pow: return finite(std::pow(number(0), number(1)));
	case fn::floor: return std::floor(number(0));
	case fn::ceil: return std::ceil(number(0));
	case fn::round: return std::round(number(0));
	case fn::exp: return finite(std::exp(number(0)));
	case fn::log: return finite(std::log(number(0)));
	case fn::regex_matches: return regex_matches(text(0), text(1));
	case fn::regex_search: return regex_search(text(0), text(1));
	case fn::regex_replace: return regex_replace(text(0), text(1), text(2));
	}
	throw std::logic_error("unknown standard library function");
}
