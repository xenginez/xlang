#pragma once

#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "common/global.h"

namespace x
{
	struct foreign_signature
	{
		std::string library;
		std::string symbol;
		std::vector<basetype_t> parameters;
		basetype_t result = basetype_t::void_;
		bool is_static = false;
	};

	struct foreign_value
	{
		std::uint64_t integer = 0;
		double number = 0.0;
		std::string text;
	};

	class foreign_runtime
	{
	public:
		explicit foreign_runtime(std::filesystem::path module_directory);
		~foreign_runtime();
		foreign_runtime(const foreign_runtime &) = delete;
		foreign_runtime &operator=(const foreign_runtime &) = delete;

		foreign_value call(const foreign_signature &signature, std::span<const foreign_value> arguments);

	private:
		struct state;
		std::unique_ptr<state> _state;
	};
}
