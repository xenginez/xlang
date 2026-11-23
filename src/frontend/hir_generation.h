#pragma once

#include <filesystem>
#include <memory>
#include <span>
#include <string_view>

namespace x
{
	class hir_module;
	struct source_module;

	std::shared_ptr<hir_module> generate_hir(std::span<const source_module> sources, bool library = false,
		std::string_view entry = {}, const std::filesystem::path &module_directory = {});
}
