#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "common/global.h"

namespace x
{
	struct foreign_type
	{
		basetype_t scalar = basetype_t::void_;
		bool byte_buffer = false;
		std::optional<std::uint32_t> struct_index;
		std::vector<foreign_type> fields;
	};

	struct foreign_signature
	{
		std::string library;
		std::string symbol;
		std::vector<foreign_type> parameters;
		foreign_type result;
		bool is_static = false;
		std::uint32_t fixed_arguments = 0;
	};

	struct foreign_value
	{
		std::uint64_t integer = 0;
		double number = 0.0;
		std::string text;
		std::span<std::byte> bytes;
		void *pointer = nullptr;
		std::vector<foreign_value> fields;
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
