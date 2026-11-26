#include "project.h"

#include <algorithm>
#include <initializer_list>
#include <sstream>
#include <stdexcept>
#include <string_view>

#include <toml.hpp>

#include "common/module_file.h"
#include "common/digest.h"

namespace
{
	using table = toml::value::table_type;

	const table &read_table(const table &parent, const std::string &key, bool required = false)
	{
		static const table empty;
		const auto found = parent.find(key);
		if (found == parent.end() && !required)
			return empty;
		if (found == parent.end() || !found->second.is_table())
			throw std::runtime_error("expected a [" + key + "] table");
		return found->second.as_table();
	}

	void check_keys(const table &values, std::string_view section, std::initializer_list<std::string_view> keys)
	{
		for (const auto &[key, value] : values)
			if (std::find(keys.begin(), keys.end(), key) == keys.end())
				throw std::runtime_error("unsupported project setting '" + std::string(section) + key + "'");
	}

	std::string read_string(const table &values, const std::string &key, std::string_view setting, std::string fallback = {})
	{
		const auto found = values.find(key);
		if (found == values.end())
			return fallback;
		if (found->second.is_string())
		{
			auto value = toml::get<std::string>(found->second);
			if (!value.empty() && value.find('\0') == std::string::npos)
				return value;
		}
		throw std::runtime_error("expected a nonempty string for '" + std::string(setting) + "'");
	}

	std::filesystem::path relative_path(std::string_view path, std::string_view setting)
	{
		auto result = x::utf8_path(path);
		if (result.has_root_path())
			throw std::runtime_error("expected a relative path for '" + std::string(setting) + "'");
		return result;
	}

	bool is_package_name(std::string_view name)
	{
		return !name.empty() && name.front() != '.' && name.find_first_not_of(
			"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") == std::string_view::npos;
	}
}

x::project_config x::load_project(const std::filesystem::path &manifest, const std::string &display_name)
{
	const auto data = read_file(manifest);
	const auto *bytes = data.empty() ? "" : reinterpret_cast<const char *>(data.data());
	std::istringstream text(std::string(bytes, data.size()));
	const auto document = toml::parse(text, display_name);
	const auto &root = document.as_table();
	check_keys(root, "", {"project", "build", "dependencies"});
	const auto &project = read_table(root, "project", true);
	const auto &build = read_table(root, "build");
	check_keys(project, "project.", {"name", "version", "sources", "root", "entry"});
	check_keys(build, "build.", {"type", "output"});
	const auto name = read_string(project, "name", "project.name");
	if (!is_package_name(name))
		throw std::runtime_error("project.name must contain letters, digits, dots, underscores or hyphens and cannot start with a dot");
	const auto kind = read_string(build, "type", "build.type", "executable");
	if (kind != "library" && kind != "executable" && kind != "module")
		throw std::runtime_error("build.type must be 'executable', 'module' or 'library'");
	const auto library = kind == "library";
	const auto entry = read_string(project, "entry", "project.entry");
	if (library && !entry.empty())
		throw std::runtime_error("library projects cannot specify project.entry");
	const auto sources = relative_path(read_string(project, "sources", "project.sources", "src"), "project.sources");
	const auto source = relative_path(read_string(project, "root", "project.root", library ? "lib.x" : "main.x"), "project.root");
	const auto output = relative_path(read_string(build, "output", "build.output", "build/" + name + ".xmod"), "build.output");
	if (source.extension() != ".x" || output.extension() != ".xmod")
		throw std::runtime_error("project.root must name a .x file and build.output must name a .xmod file");
	const auto directory = std::filesystem::canonical(manifest).parent_path();
	project_config config{name, read_string(project, "version", "project.version"), (directory / sources / source).lexically_normal(),
		(directory / output).lexically_normal(), library, entry};
	for (const auto &[key, value] : read_table(root, "dependencies"))
	{
		const auto setting = "dependencies." + key;
		if (!is_package_name(key) || !value.is_table())
			throw std::runtime_error("expected a dependency table for '" + setting + "'");
		const auto &fields = value.as_table();
		check_keys(fields, setting + ".", {"path", "version", "url", "hash", "git", "tag", "rev", "manifest"});
		const auto version = read_string(fields, "version", setting + ".version");
		if (const auto git = read_string(fields, "git", setting + ".git"); !git.empty())
		{
			check_keys(fields, setting + ".", {"git", "tag", "rev", "manifest", "version"});
			if (!git.starts_with("https://") && !git.starts_with("http://") && !git.starts_with("file://"))
				throw std::runtime_error("Git dependency must use an HTTP, HTTPS or file URL for '" + setting + "'");
			const auto tag = read_string(fields, "tag", setting + ".tag");
			auto revision = read_string(fields, "rev", setting + ".rev");
			if (tag.empty() && revision.empty() && version.empty())
				throw std::runtime_error("Git dependency requires a version constraint, tag or full commit revision for '" + setting + "'");
			if (!revision.empty() && ((revision.size() != 40 && revision.size() != 64) ||
				revision.find_first_not_of("0123456789abcdefABCDEF") != revision.npos))
				throw std::runtime_error("expected a full hexadecimal Git commit revision for '" + setting + "'");
			for (auto &unit : revision)
				if (unit >= 'A' && unit <= 'F')
					unit = static_cast<char>(unit + ('a' - 'A'));
			const auto path = relative_path(read_string(fields, "manifest", setting + ".manifest", "xlang.xproj"),
				setting + ".manifest");
			if (path.extension() != ".xproj")
				throw std::runtime_error("expected a .xproj manifest for '" + setting + "'");
			config.dependencies.emplace(key, project_dependency{
				.version = version, .git = git, .tag = tag, .revision = std::move(revision), .manifest = path});
			continue;
		}
		check_keys(fields, setting + ".", {"path", "version", "url", "hash"});
		if (const auto url = read_string(fields, "url", setting + ".url"); !url.empty())
		{
			if (fields.contains("path"))
				throw std::runtime_error("choose a path or URL for '" + setting + "'");
			const auto hash = read_string(fields, "hash", setting + ".hash");
			config.dependencies.emplace(key, project_dependency{{}, version, url,
				hash.empty() ? std::string{} : sha256_constraint(hash)});
			continue;
		}
		if (fields.contains("hash"))
			throw std::runtime_error("hash requires a URL dependency for '" + setting + "'");
		const auto file = relative_path(read_string(fields, "path", setting + ".path"), setting + ".path");
		if (file.extension() != ".xproj" && file.extension() != ".xmod")
			throw std::runtime_error("expected a .xproj or .xmod path for '" + setting + "'");
		config.dependencies.emplace(key, project_dependency{(directory / file).lexically_normal(), version});
	}
	return config;
}
