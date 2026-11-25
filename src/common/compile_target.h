#pragma once

#include <string>
#include <string_view>

#include "global.h"

namespace x
{
	struct compile_target
	{
		std::string triple;
		arch_t architecture;
		platform_t platform;

		std::string_view object_extension() const { return platform == platform_t::windows ? ".obj" : ".o"; }
	};
}
