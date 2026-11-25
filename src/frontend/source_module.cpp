#include "source_module.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <set>
#include <stdexcept>

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

#include "common/bytecode.h"
#include "common/library_version.h"
#include "common/module_file.h"
#include "build_fingerprint.h"
#include "compiler.h"
#include "logger.h"
#include "parser.h"
#include "remote_source.h"
#include "scanner.h"
#include "template_source.h"

namespace
{
	using namespace x;

	struct diagnostics_reported {};

	constexpr arch_t host_architecture()
	{
#if defined(_M_X64) || defined(__x86_64__)
		return arch_t::x64;
#elif defined(_M_ARM64) || defined(__aarch64__)
		return arch_t::arm64;
#elif defined(__mips64) || defined(__mips64__)
		return arch_t::mips64;
#elif defined(__riscv_xlen) && __riscv_xlen == 64
		return arch_t::risc64;
#else
		return arch_t::none;
#endif
	}

	constexpr platform_t host_platform()
	{
#if defined(__EMSCRIPTEN__)
		return platform_t::web;
#elif defined(_WIN32)
		return platform_t::windows;
#elif defined(__ANDROID__)
		return platform_t::android;
#elif defined(__APPLE__) && TARGET_OS_IPHONE
		return platform_t::ios;
#elif defined(__APPLE__)
		return platform_t::macos;
#elif defined(__linux__)
		return platform_t::linux;
#else
		return platform_t::none;
#endif
	}

	bool matches_target(const import_node &import)
	{
		const auto allowed = [](auto filter, auto target) {
			using bits = std::underlying_type_t<decltype(filter)>;
			return filter == decltype(filter)::none || (static_cast<bits>(filter) & static_cast<bits>(target)) != 0;
		};
		return allowed(import.arch, host_architecture()) && allowed(import.platform, host_platform());
	}

	std::filesystem::path standard_source(std::string_view name)
	{
		const auto module = name.substr(4);
		if (module.empty() || module.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string_view::npos)
			throw std::runtime_error("unknown standard library module");
		const auto filename = std::string(module) + ".x";
	#ifdef _WIN32
		wchar_t *override_dir = nullptr;
		if (_wdupenv_s(&override_dir, nullptr, L"XLANG_STDLIB_DIR") != 0)
			throw std::runtime_error("cannot read XLANG_STDLIB_DIR");
		const std::unique_ptr<wchar_t, decltype(&std::free)> directory(override_dir, std::free);
		if (directory && *directory.get())
			return std::filesystem::path(directory.get()) / filename;
	#else
		if (const auto *override_dir = std::getenv("XLANG_STDLIB_DIR"); override_dir && *override_dir)
			return std::filesystem::path(override_dir) / filename;
	#endif
		const auto source = utf8_path(XLANG_STDLIB_SOURCE) / filename;
		if (std::filesystem::is_regular_file(source))
			return source;
		const auto installed = utf8_path(XLANG_STDLIB_INSTALLED) / filename;
		if (std::filesystem::is_regular_file(installed))
			return installed;
		throw std::runtime_error("unknown standard library module");
	}

	class source_loader
	{
	public:
		source_loader(const module_environment *environment, build_fingerprint *fingerprint, bool export_templates)
			: _environment(environment), _fingerprint(fingerprint), _export_templates(export_templates) {}

		std::vector<source_module> load(const std::filesystem::path &root, std::string_view name)
		{
			_module_directory = _environment ? _environment->directory : std::filesystem::canonical(root).parent_path();
			load_file(root, name, 0);
			return std::move(_sources);
		}

	private:
		struct library_record
		{
			std::shared_ptr<const module_library_interface> exports;
			std::string version;
			std::optional<std::size_t> template_scope;
		};

		source_module::binary_import load_library(const std::filesystem::path &path, std::size_t depth, const module *artifact,
			std::string_view constraint = {}, std::string_view project_constraint = {})
		{
			const auto key = std::filesystem::weakly_canonical(path);
			if (!artifact && _environment)
				if (const auto found = _environment->artifacts.find(key); found != _environment->artifacts.end())
					artifact = found->second;
			const auto file = artifact ? key : std::filesystem::canonical(path);
			const auto relative = path.lexically_relative(_module_directory);
			if (relative.empty())
				throw std::runtime_error("cannot describe the import relative to the module directory");
			if (_fingerprint)
			{
				_fingerprint->add("binary import");
				_fingerprint->add_path(file);
				_fingerprint->add_path(relative);
			}
			const auto utf8 = relative.generic_u8string();
			const std::string runtime_path(utf8.begin(), utf8.end());
			auto &library = _library_exports[file];
			std::string template_source;
			if (!library.exports)
			{
				const auto disk_bytes = artifact ? std::vector<std::byte>{} : read_file(file);
				const auto compiled = artifact ? nullptr : module::load_from_memory(disk_bytes);
				if (_fingerprint)
				{
					if (artifact)
						_fingerprint->add(module::save_to_memory(*artifact));
					else
						_fingerprint->add(disk_bytes);
				}
				if (!artifact)
					artifact = compiled.get();
				if (!artifact || artifact->_version != module_version)
					throw std::runtime_error("invalid or unsupported xlang library module");
				library.version = read_library_version(*artifact);
				library.exports = std::make_shared<const module_library_interface>(
					module_interface_reader(*artifact, _export_types, path).exports());
				template_source = read_template_source(*artifact);
			}
			std::vector<std::string> requirements;
			for (const auto required : {constraint, project_constraint})
				if (!required.empty())
				{
					if (!library_version_matches(library.version, required))
						throw std::runtime_error("library requires version '" + std::string(required) + "', found '" +
							(library.version.empty() ? "unversioned" : library.version) + "'");
					requirements.emplace_back(required);
				}
			if (!template_source.empty())
				load_template_scope(file, runtime_path, template_source, depth, library);
			return {runtime_path, library.exports, std::move(requirements), library.template_scope};
		}

		source_module::binary_import load_package(const std::string &name, std::string_view constraint, std::size_t depth)
		{
			if (_environment)
				if (const auto found = _environment->packages.find(name); found != _environment->packages.end())
					return load_library(found->second.file, depth, found->second.compiled, constraint, found->second.version);
			throw std::runtime_error("package '" + name + "' is not a declared project dependency");
		}

		static std::shared_ptr<program_node> parse(std::span<const std::byte> bytes, std::string_view name)
		{
			std::string_view source(bytes.empty() ? "" : reinterpret_cast<const char *>(bytes.data()), bytes.size());
			if (source.starts_with("\xEF\xBB\xBF"))
				source.remove_prefix(3);

			scanner scanner;
			auto tokens = scanner.tokens(name, source);
			for (const auto &token : tokens)
			{
				if (token.is(token_t::unknown))
				{
					logger::log_error("scan", token.value(), {std::string(name), token.line(), token.column()});
					throw diagnostics_reported{};
				}
			}
			std::erase_if(tokens, [](const token &token) { return token.is_comment(); });

			parser parser;
			auto program = std::dynamic_pointer_cast<program_node>(parser.parse(tokens));
			if (!program)
				throw diagnostics_reported{};
			return program;
		}

		void load_template_scope(const std::filesystem::path &path, const std::string &runtime_path,
			const std::string &source, std::size_t depth, library_record &library)
		{
			if (depth >= 128)
				throw std::runtime_error("library template import nesting limit exceeded");
			if (source.size() > module::max_file_size - _source_bytes)
				throw std::runtime_error("source files and library templates exceed 16 MiB in total");
			_source_bytes += source.size();
			const auto bytes = std::as_bytes(std::span(source.data(), source.size()));
			const auto program = parse(bytes, runtime_path + " templates");
			validate_template_source(*program);
			const auto index = _sources.size();
			library.template_scope = index;
			_sources.push_back({.program = program, .embedded = true});
			resolve_imports(index, path, {}, depth);
			auto self = std::make_shared<import_node>(1, 1);
			self->import_type = import_t::module_;
			self->source = runtime_path;
			program->nodes.insert(program->nodes.begin(), std::move(self));
			_sources[index].binary_libraries.emplace("", source_module::binary_import{runtime_path, library.exports});
		}

		std::size_t load_file(const std::filesystem::path &file, std::string_view name, std::size_t depth)
		{
			return load_source(std::filesystem::canonical(file), {}, std::string(name), depth);
		}

		std::size_t load_url(std::string_view reference, std::string_view base, std::size_t depth)
		{
			auto address = source_url(reference, base);
			return load_source({}, address, address, depth);
		}

		std::size_t loaded_source(std::size_t index) const
		{
			if (_visiting.contains(index))
				throw std::runtime_error("cyclic source import");
			return index;
		}

		std::size_t load_source(const std::filesystem::path &path, std::string url, std::string name, std::size_t depth)
		{
			if (depth >= 128)
				throw std::runtime_error("source import nesting limit exceeded");
			const bool remote = !url.empty();
			const auto local_name = path.generic_u8string();
			const auto identity = remote ? url : std::string(local_name.begin(), local_name.end());
			if (const auto known = _locations.find(identity); known != _locations.end())
				return loaded_source(known->second);

			std::vector<std::byte> bytes;
			if (remote)
			{
				auto downloaded = fetch_source(url, module::max_file_size - _source_bytes);
				url = std::move(downloaded.url);
				name = url;
				if (const auto known = _locations.find(url); known != _locations.end())
				{
					_locations.emplace(identity, known->second);
					return loaded_source(known->second);
				}
				bytes = std::move(downloaded.bytes);
			}
			else
				bytes = read_file(path);
			if (bytes.size() > module::max_file_size - _source_bytes)
				throw std::runtime_error("source files exceed 16 MiB in total");
			_source_bytes += bytes.size();
			if (_fingerprint)
			{
				_fingerprint->add(remote ? "remote source" : "source");
				if (remote)
					_fingerprint->add(url);
				else
					_fingerprint->add_path(path);
				_fingerprint->add(name);
				_fingerprint->add(bytes);
			}

			const auto index = _sources.size();
			_locations.emplace(identity, index);
			if (remote)
				_locations.emplace(url, index);
			_visiting.insert(index);
			const auto program = parse(bytes, name);
			std::erase_if(program->nodes, [](const auto &node) {
				const auto *import = dynamic_cast<const import_node *>(node.get());
				return import && !matches_target(*import);
			});
			_sources.push_back({program, {}, {}, {}, remote});
			resolve_imports(index, path, url, depth);
			if (index == 0 && _export_templates)
				_sources[index].template_source = export_template_source(_sources[index], bytes);
			_visiting.erase(index);
			return index;
		}

		void resolve_imports(std::size_t index, const std::filesystem::path &path, std::string_view url, std::size_t depth)
		{
			const auto program = _sources[index].program;
			const auto name = program->path();
			const bool remote = !url.empty();
			std::set<std::string> aliases;
			for (const auto &node : program->nodes)
			{
				const auto *import = dynamic_cast<const import_node *>(node.get());
				if (!import)
					continue;
				try
				{
					if (!aliases.insert(import->alias).second)
						throw std::runtime_error("duplicate import alias '" + import->alias + "'");
					if (!import->version.empty() && import->import_type != import_t::module_ && import->import_type != import_t::package_)
						throw std::runtime_error("version constraints require a binary module or package import");
					if (import->import_type == import_t::module_)
					{
						if (remote || import->source.find("://") != std::string::npos)
							throw std::runtime_error("binary module imports require a local path");
						const auto library = (path.parent_path() / relative_module_path(import->source)).lexically_normal();
						auto dependency = load_library(library, depth + 1, nullptr, import->version);
						if (dependency.template_scope)
							_sources[index].dependencies.emplace(import->alias, *dependency.template_scope);
						_sources[index].binary_libraries.emplace(import->alias, std::move(dependency));
						continue;
					}
					if (import->import_type == import_t::package_)
					{
						auto dependency = load_package(import->source, import->version, depth + 1);
						if (dependency.template_scope)
							_sources[index].dependencies.emplace(import->alias, *dependency.template_scope);
						_sources[index].binary_libraries.emplace(import->alias, std::move(dependency));
						continue;
					}
					if (import->import_type == import_t::dynamic_)
					{
						if (remote)
							throw std::runtime_error("dynamic library imports require a local source file");
						if (import->source.find('\0') != std::string::npos)
							throw std::runtime_error("import paths cannot contain NUL bytes");
						const auto path = utf8_path(import->source);
						const auto extension = path.extension();
						if (path.has_root_path() || (extension != ".dll" && extension != ".so" && extension != ".dylib"))
							throw std::runtime_error("expected a relative .dll, .so or .dylib path");
						_sources[index].foreign_libraries.emplace(import->alias, foreign_library_import{import->source, false});
						continue;
					}
					if (import->import_type == import_t::static_)
					{
						if (!valid_static_library_name(import->source))
							throw std::runtime_error("expected a static library name with letters, digits, underscores or hyphens");
						_sources[index].foreign_libraries.emplace(import->alias, foreign_library_import{import->source, true});
						continue;
					}
					if (import->import_type != import_t::source_)
						throw std::runtime_error("only source, xlang module and native library imports are supported");
					if (import->source == "std.internal" || import->source == "std.async")
						continue;
					if (import->source.starts_with("std."))
					{
						const auto resolved = standard_source(import->source);
						const auto utf8 = resolved.generic_u8string();
						const auto dependency = load_file(resolved, std::string(utf8.begin(), utf8.end()), depth + 1);
						_sources[index].dependencies.emplace(import->alias, dependency);
						continue;
					}
					if (remote || import->source.find("://") != std::string::npos)
					{
						const auto dependency = load_url(import->source, url, depth + 1);
						_sources[index].dependencies.emplace(import->alias, dependency);
						continue;
					}
					if (import->source.find('\0') != std::string::npos)
						throw std::runtime_error("import paths cannot contain NUL bytes");
					const auto target = utf8_path(import->source);
					if (target.has_root_path() || target.extension() != ".x")
						throw std::runtime_error("expected a relative path to a .x source file");
					const auto resolved = (path.parent_path() / target).lexically_normal();
					const auto utf8 = resolved.u8string();
					const auto dependency = load_file(resolved, std::string(utf8.begin(), utf8.end()), depth + 1);
					_sources[index].dependencies.emplace(import->alias, dependency);
				}
				catch (const std::exception &error)
				{
					throw std::runtime_error(std::format("{}({}:{}): import '{}': {}",
						name, import->line(), import->column(), import->source, error.what()));
				}
			}
		}

		std::map<std::string, std::size_t> _locations;
		std::set<std::size_t> _visiting;
		const module_environment *_environment;
		build_fingerprint *_fingerprint;
		bool _export_templates;
		std::filesystem::path _module_directory;
		module_type_pool _export_types;
		std::map<std::filesystem::path, library_record> _library_exports;
		std::vector<source_module> _sources;
		std::size_t _source_bytes = 0;
	};
}

std::vector<x::source_module> x::load_source_modules(const std::filesystem::path &root, std::string_view display_name,
	const module_environment *environment, build_fingerprint *fingerprint, bool export_templates)
try
{
	return source_loader(environment, fingerprint, export_templates).load(root, display_name);
}
catch (const diagnostics_reported &)
{
	return {};
}
