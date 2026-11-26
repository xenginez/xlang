#include "library_version.h"

#include <array>
#include <compare>
#include <set>
#include <stdexcept>
#include <vector>

#include "module.h"

namespace
{
	using namespace x;
	constexpr auto version_section = "library_version";
	constexpr auto requirements_section = "library_version_requirements";
	constexpr std::string_view digits = "0123456789";
	constexpr std::string_view identifier_chars = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-";

	std::string_view trim(std::string_view input)
	{
		constexpr std::string_view spaces = " \t\r\n";
		const auto begin = input.find_first_not_of(spaces);
		return begin == input.npos ? std::string_view{} : input.substr(begin, input.find_last_not_of(spaces) - begin + 1);
	}

	bool numeric(std::string_view input) { return !input.empty() && input.find_first_not_of(digits) == input.npos; }

	std::vector<std::string_view> identifiers(std::string_view list, bool prerelease)
	{
		std::vector<std::string_view> result;
		for (;;)
		{
			const auto dot = list.find('.');
			const auto part = list.substr(0, dot);
			if (part.empty() || part.find_first_not_of(identifier_chars) != part.npos ||
				(prerelease && numeric(part) && part.size() > 1 && part.front() == '0'))
				throw std::runtime_error("invalid semantic version identifier");
			result.push_back(part);
			if (dot == list.npos)
				return result;
			list.remove_prefix(dot + 1);
		}
	}

	struct semantic_version
	{
		std::array<std::string_view, 3> release;
		std::vector<std::string_view> prerelease;
	};

	semantic_version parse_semantic_version(std::string_view input)
	{
		semantic_version result;
		if (const auto build = input.find('+'); build != input.npos)
		{
			identifiers(input.substr(build + 1), false);
			input = input.substr(0, build);
		}
		if (const auto pre = input.find('-'); pre != input.npos)
		{
			result.prerelease = identifiers(input.substr(pre + 1), true);
			input = input.substr(0, pre);
		}
		for (std::size_t index = 0; index < result.release.size(); ++index)
		{
			const auto dot = input.find('.');
			const auto part = input.substr(0, dot);
			if (!numeric(part) || (part.size() > 1 && part.front() == '0') ||
				((dot == input.npos) != (index + 1 == result.release.size())))
				throw std::runtime_error("expected a semantic version of the form major.minor.patch");
			result.release[index] = part;
			if (dot != input.npos)
				input.remove_prefix(dot + 1);
		}
		return result;
	}

	std::strong_ordering compare_number(std::string_view first, std::string_view second)
	{
		const auto length = first.size() <=> second.size();
		return length != 0 ? length : first <=> second;
	}

	std::strong_ordering compare_version(const semantic_version &first, const semantic_version &second)
	{
		for (std::size_t index = 0; index < first.release.size(); ++index)
			if (const auto order = compare_number(first.release[index], second.release[index]); order != 0)
				return order;
		if (first.prerelease.empty() != second.prerelease.empty())
			return first.prerelease.empty() <=> second.prerelease.empty();
		for (std::size_t index = 0; index < first.prerelease.size() && index < second.prerelease.size(); ++index)
		{
			const auto left = first.prerelease[index];
			const auto right = second.prerelease[index];
			const bool left_number = numeric(left);
			const bool right_number = numeric(right);
			if (left_number != right_number)
				return right_number <=> left_number;
			const auto order = left_number ? compare_number(left, right) : left <=> right;
			if (order != 0)
				return order;
		}
		return first.prerelease.size() <=> second.prerelease.size();
	}

	const module::custom_section::entry *find_section(const module &source, std::string_view name)
	{
		const module::custom_section::entry *found = nullptr;
		for (const auto &section : source._custom.entries)
			if (section.name == name)
			{
				if (found)
					throw std::runtime_error("duplicate library version metadata");
				found = &section;
			}
		return found;
	}
}

bool x::library_version_matches(std::string_view version, std::string_view constraints)
{
	if (constraints.empty())
		return true;
	bool matched = !version.empty();
	for (;;)
	{
		const auto comma = constraints.find(',');
		const auto term = trim(constraints.substr(0, comma));
		if (term.empty())
			throw std::runtime_error("empty library version constraint");
		const auto count = term.find_first_not_of("<>=");
		if (count == term.npos)
			throw std::runtime_error("missing library version comparison bound");
		if (count == 0)
			matched = (version == term) && matched;
		else
		{
			const auto operation = term.substr(0, count);
			if (operation != "<" && operation != "<=" && operation != ">" && operation != ">=" && operation != "=")
				throw std::runtime_error("invalid library version comparison");
			const auto bound = parse_semantic_version(trim(term.substr(count)));
			if (!version.empty())
			{
				const auto order = compare_version(parse_semantic_version(version), bound);
				const bool include_equal = operation.back() == '=';
				const bool included = (include_equal && order == 0) ||
					(operation.front() == '<' && order < 0) || (operation.front() == '>' && order > 0);
				matched &= included;
			}
		}
		if (comma == constraints.npos)
			return matched;
		constraints.remove_prefix(comma + 1);
	}
}

std::optional<std::strong_ordering> x::compare_semantic_versions(std::string_view first, std::string_view second)
{
	try { return compare_version(parse_semantic_version(first), parse_semantic_version(second)); }
	catch (const std::runtime_error &) { return {}; }
}

std::string x::read_library_version(const module &source)
{
	const auto *section = find_section(source, version_section);
	if (!section)
		return {};
	std::string version;
	const auto position = module::read_str(section->data, 0, version);
	if (static_cast<std::size_t>(position) != section->data.size() || version.empty())
		throw std::runtime_error("invalid library version metadata");
	return version;
}

void x::write_library_version(module &target, std::string_view version)
{
	if (version.empty())
		return;
	auto &section = target._custom.entries.emplace_back(module::custom_section::entry{version_section, {}});
	module::write_str(section.data, std::string(version));
}

x::library_version_requirements x::read_version_requirements(const module &source)
{
	library_version_requirements result;
	const auto *section = find_section(source, requirements_section);
	if (!section)
		return result;
	std::set<std::string_view> imports;
	for (const auto &dependency : source._import.modules)
		imports.insert(source._string.strings.at(dependency.name));
	int position = 0;
	while (static_cast<std::size_t>(position) < section->data.size())
	{
		std::string name, version;
		position += module::read_str(section->data, position, name);
		position += module::read_str(section->data, position, version);
		if (!imports.contains(name) || trim(version).empty())
			throw std::runtime_error("invalid library version requirement");
		result.emplace(std::move(name), std::move(version));
	}
	return result;
}

void x::write_version_requirements(module &target, const library_version_requirements &requirements)
{
	if (requirements.empty())
		return;
	auto &section = target._custom.entries.emplace_back(module::custom_section::entry{requirements_section, {}});
	for (const auto &[name, constraint] : requirements)
	{
		module::write_str(section.data, name);
		module::write_str(section.data, constraint);
	}
}
