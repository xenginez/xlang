#pragma once

namespace x
{
	class mir_module;

	void eliminate_nonescaping_aggregates(mir_module &module);
}
