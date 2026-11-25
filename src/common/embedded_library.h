#pragma once

#include <map>

#include "module.h"

namespace x
{
	using embedded_libraries = std::map<std::string, std::vector<std::byte>>;
	using embedded_import_paths = std::map<std::string, std::string, std::less<>>;
	embedded_libraries read_embedded_libraries(const module &source);
	void write_embedded_libraries(module &target, const embedded_libraries &libraries);
	embedded_import_paths read_embedded_import_paths(const module &source);
	void write_embedded_import_paths(module &target, const embedded_import_paths &paths);
}
