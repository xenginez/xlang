#include "module.h"

std::vector<std::byte> x::module::save_to_memory(const module &mod)
{
	return std::vector<std::byte>();
}

std::shared_ptr<module> x::module::load_from_memory(const std::vector<std::byte> &data)
{
	return std::shared_ptr<module>();
}
