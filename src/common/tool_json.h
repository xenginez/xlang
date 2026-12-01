#pragma once

#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace x
{
	struct json_error : std::runtime_error
	{
		using std::runtime_error::runtime_error;
	};

	struct json
	{
		struct number { std::string spelling; };
		using array = std::vector<json>;
		using object = std::map<std::string, json, std::less<>>;

		std::variant<std::nullptr_t, bool, number, std::string, array, object> value;

		const json *find(std::string_view key) const;
		const std::string &string() const;
		const array &items() const;
	};

	json parse_json(std::string_view input);
	std::string quote_json(std::string_view input);
}
