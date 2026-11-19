#pragma once

#include <iosfwd>

#include "common/module.h"

namespace x
{
	std::int32_t execute(const module &mod, std::ostream &output);
}
