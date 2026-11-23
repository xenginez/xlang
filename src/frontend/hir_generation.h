#pragma once

#include <memory>
#include <span>

namespace x
{
	class hir_module;
	struct source_module;

	std::shared_ptr<hir_module> generate_hir(std::span<const source_module> sources, bool library = false);
}
