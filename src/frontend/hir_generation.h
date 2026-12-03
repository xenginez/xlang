#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string_view>

namespace x
{
	class hir_module;
	class hir_function;
	struct source_module;

	using function_reference_handler = std::function<void(std::string_view path, std::size_t line,
		std::size_t column, const hir_function &target)>;
	enum class source_symbol_kind { local, parameter, global, type };
	struct source_symbol
	{
		std::string_view path;
		std::size_t line;
		std::size_t column;
		std::string_view name;
		source_symbol_kind kind;
	};
	using symbol_reference_handler = std::function<void(std::string_view path, std::size_t line,
		std::size_t column, const source_symbol &target, std::string_view type, const source_symbol *type_definition)>;

	std::shared_ptr<hir_module> generate_hir(std::span<const source_module> sources, bool library = false,
		std::string_view entry = {}, const std::filesystem::path &module_directory = {}, const function_reference_handler &references = {},
		const symbol_reference_handler &symbols = {});
}
