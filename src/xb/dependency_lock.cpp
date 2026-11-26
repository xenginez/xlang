#include "dependency_lock.h"

#include <sstream>
#include <stdexcept>

#include <toml.hpp>

#include "common/digest.h"
#include "common/module_file.h"

namespace
{
	std::string key_for(std::string_view kind, std::string_view location)
	{
		return std::string(kind) + " " +
			(kind == "file" ? std::string(location) : x::sha256(std::as_bytes(std::span(location))));
	}
}

x::dependency_lock::dependency_lock(const std::filesystem::path &manifest, dependency_lock_mode mode)
	: _mode(mode), _file(manifest)
{
	_file.replace_extension(".xlock");
	if (_mode != dependency_lock_mode::verify)
		return;
	if (!std::filesystem::is_regular_file(_file))
		throw std::runtime_error("dependency lock file is missing");
	const auto bytes = read_file(_file);
	std::istringstream contents(std::string(bytes.empty() ? "" : reinterpret_cast<const char *>(bytes.data()), bytes.size()));
	const auto document = toml::parse(contents, "dependency lock");
	const auto &root = document.as_table();
	if (root.size() != 2 || toml::find<int>(document, "format") != 1)
		throw std::runtime_error("unsupported dependency lock format");
	for (const auto &[key, value] : document.at("dependencies").as_table())
	{
		const auto identity = toml::get<std::string>(value);
		if (key.starts_with("git ") && identity.size() == 40)
		{
			if (identity.find_first_not_of("0123456789abcdef") != identity.npos)
				throw std::runtime_error("invalid Git revision in dependency lock");
		}
		else if (sha256_constraint(identity) != identity)
			throw std::runtime_error("invalid identity in dependency lock");
		_expected.emplace(key, identity);
	}
}

std::string_view x::dependency_lock::expected(std::string_view kind, std::string_view location) const
{
	if (_mode != dependency_lock_mode::verify)
		return {};
	const auto key = key_for(kind, location);
	const auto found = _expected.find(key);
	if (found == _expected.end())
		throw std::runtime_error("dependency is missing from the lock: " + key);
	return found->second;
}

void x::dependency_lock::record(std::string_view kind, std::string_view location, std::string_view identity)
{
	if (_mode == dependency_lock_mode::off)
		return;
	if (_mode == dependency_lock_mode::verify && expected(kind, location) != identity)
		throw std::runtime_error("dependency changed since it was locked: " + key_for(kind, location));
	const auto [record, added] = _observed.try_emplace(key_for(kind, location), identity);
	if (!added && record->second != identity)
		throw std::runtime_error("dependency changed during the build: " + record->first);
}

void x::dependency_lock::verify() const
{
	if (_mode == dependency_lock_mode::verify && _expected != _observed)
		throw std::runtime_error("dependency lock has entries that the build did not use");
}

void x::dependency_lock::write() const
{
	if (_mode != dependency_lock_mode::write)
		return;
	std::string contents = "format = 1\n\n[dependencies]\n";
	for (const auto &[key, identity] : _observed)
		contents += toml::format(toml::value(key)) + " = " + toml::format(toml::value(identity)) + "\n";
	write_file_atomically(_file, std::as_bytes(std::span(contents)));
}
