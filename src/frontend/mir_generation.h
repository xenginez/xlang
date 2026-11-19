#pragma once

#include <memory>

namespace x
{
	class hir_module;
	class mir_module;

	std::shared_ptr<mir_module> generate_mir(const hir_module &hir);
}
