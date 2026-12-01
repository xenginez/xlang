#pragma once

namespace x
{
	class mir_module;
	class module;

	x::module generate_bytecode(const mir_module &mir, bool debug_information);
}
