#pragma once

#include <iosfwd>
#include <filesystem>

#include "common/module.h"

namespace x
{
	std::int32_t execute(const module &mod, std::ostream &output, const std::filesystem::path &module_directory = {});
}
