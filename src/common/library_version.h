#pragma once

#include <compare>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace x
{
	class module;
	using library_version_requirements = std::multimap<std::string, std::string, std::less<>>;

	bool library_version_matches(std::string_view version, std::string_view constraint);
	std::optional<std::strong_ordering> compare_semantic_versions(std::string_view first, std::string_view second);
	std::string read_library_version(const module &source);
	void write_library_version(module &target, std::string_view version);
	library_version_requirements read_version_requirements(const module &source);
	void write_version_requirements(module &target, const library_version_requirements &requirements);
}
