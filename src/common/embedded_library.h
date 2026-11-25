#pragma once

#include <map>

#include "module.h"

namespace x
{
	using embedded_libraries = std::map<std::string, std::vector<std::byte>>;
	embedded_libraries read_embedded_libraries(const module &source);
	void write_embedded_libraries(module &target, const embedded_libraries &libraries);
}
