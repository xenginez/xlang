#pragma once

#include <cstddef>
#include <span>
#include <string>

namespace x
{
	class module;
	class program_node;
	struct source_module;

	std::string export_template_source(const source_module &source, std::span<const std::byte> bytes);
	std::string read_template_source(const module &artifact);
	void write_template_source(module &artifact, const std::string &source);
	void validate_template_source(const program_node &program);
}
