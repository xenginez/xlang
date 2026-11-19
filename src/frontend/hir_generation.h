#pragma once

#include <memory>
#include <span>

namespace x
{
	class hir_module;
	struct source_module;

	// Binds names and type-checks the supported scalar subset while building HIR.
	std::shared_ptr<hir_module> generate_hir(std::span<const source_module> sources);
}
