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

	std::shared_ptr<hir_module> generate_hir(std::span<const source_module> sources, bool library = false,
		std::string_view entry = {}, const std::filesystem::path &module_directory = {}, const function_reference_handler &references = {});
}
