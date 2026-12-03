#include "source_module.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <set>
#include <stdexcept>
#include <tuple>

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

#include "common/bytecode.h"
#include "common/digest.h"
#include "common/library_version.h"
#include "common/module_file.h"
#include "build_fingerprint.h"
#include "c_header.h"
#include "compiler.h"
#include "logger.h"
#include "parser.h"
#include "remote_source.h"
#include "source_diagnostic.h"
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

	bool matches_target(const import_node &import, const compile_target *selected)
	{
		const auto allowed = [](auto filter, auto target) {
			using bits = std::underlying_type_t<decltype(filter)>;
			return filter == decltype(filter)::none || (static_cast<bits>(filter) & static_cast<bits>(target)) != 0;
		};
		return allowed(import.arch, selected ? selected->architecture : host_architecture()) &&
			allowed(import.platform, selected ? selected->platform : host_platform());
	}

	std::filesystem::path standard_source(std::string_view name)
	{
		const auto module = name.substr(4);
		if (module.empty() || module.front() < 'a' || module.front() > 'z' ||
			module.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789") != std::string_view::npos)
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
		static const auto executable = process_executable_path();
		if (!executable.empty())
		{
			const auto deployed = executable.parent_path().parent_path() / "lib" / "xlang" / filename;
			if (std::filesystem::is_regular_file(deployed))
				return deployed;
		}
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
		source_loader(embedded_libraries &embedded, const module_environment *environment,
			build_fingerprint *fingerprint, bool export_templates, const compile_target *target, const source_overlay *overlay)
			: _embedded(embedded), _environment(environment), _fingerprint(fingerprint), _export_templates(export_templates),
			  _target(target), _overlay(overlay) {}

		std::vector<source_module> load(const std::filesystem::path &root, std::string_view name)
		{
			_module_directory = _environment ? _environment->directory : source_path(root).parent_path();
			load_file(root, name, 0);
			return std::move(_sources);
		}

	private:
		std::filesystem::path source_path(const std::filesystem::path &path) const
		{
			return _overlay ? std::filesystem::weakly_canonical(path) : std::filesystem::canonical(path);
		}

		struct library_record
		{
			std::shared_ptr<const module_library_interface> exports;
			std::string version;
			std::optional<std::size_t> template_scope;
			embedded_import_paths embedded_paths;
		};

		source_module::binary_import load_library(const std::filesystem::path &path, std::size_t depth, const module *artifact,
			std::string_view constraint = {}, std::string_view project_constraint = {})
		{
			const auto key = std::filesystem::weakly_canonical(path);
			if (_environment)
				require_path_within(key, _environment->source_boundary);
			if (!artifact && _environment)
				if (const auto found = _environment->artifacts.find(key); found != _environment->artifacts.end())
					artifact = found->second;
			if (!artifact)
				if (const auto found = _embedded_artifacts.find(path.lexically_normal()); found != _embedded_artifacts.end())
					artifact = found->second.get();
			const auto bundled = _local_bundles.find(path.lexically_normal());
			const auto file = artifact || bundled != _local_bundles.end() ? key : std::filesystem::canonical(path);
			const auto relative = path.lexically_relative(_module_directory);
			if (relative.empty())
				throw std::runtime_error("cannot describe the import relative to the module directory");
			if (_fingerprint)
			{
				_fingerprint->add("binary import");
				_fingerprint->add_path(file);
				_fingerprint->add_path(relative);
				_fingerprint->add(constraint);
				_fingerprint->add(project_constraint);
			}
			const auto utf8 = relative.generic_u8string();
			const std::string runtime_path(utf8.begin(), utf8.end());
			auto &library = _library_exports[file];
			std::string template_source;
			if (!library.exports)
			{
				const auto disk_bytes = artifact || bundled != _local_bundles.end() ? std::vector<std::byte>{} : read_file(file);
				if (!artifact && bundled == _local_bundles.end() && _environment && _environment->record_dependency)
				{
					const auto absolute = file.generic_u8string();
					_environment->record_dependency("file", std::string(absolute.begin(), absolute.end()), sha256(disk_bytes));
				}
				const auto &bytes = bundled == _local_bundles.end() ? disk_bytes : bundled->second;
				const auto compiled = artifact ? nullptr : module::load_from_memory(bytes);
				if (_fingerprint)
				{
					if (artifact)
						_fingerprint->add(module::save_to_memory(*artifact));
					else
						_fingerprint->add(bytes);
				}
				if (!artifact)
					artifact = compiled.get();
				if (!artifact || artifact->_version != module_version)
					throw std::runtime_error("invalid or unsupported xlang library module");
				library.version = read_library_version(*artifact);
				library.exports = std::make_shared<const module_library_interface>(
					module_interface_reader(*artifact, _export_types, path).exports());
				library.embedded_paths = read_embedded_import_paths(*artifact);
				template_source = read_template_source(*artifact);
				if (!template_source.empty())
					for (auto &[name, payload] : read_embedded_libraries(*artifact))
					{
						const auto location = (path.parent_path() / utf8_path(name)).lexically_normal();
						const auto [existing, added] = _local_bundles.try_emplace(location, std::move(payload));
						if (!added && existing->second != payload)
							throw std::runtime_error("conflicting embedded library '" + name + "'");
					}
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

		struct remote_library
		{
			std::string name;
			std::string digest;
			std::shared_ptr<module> artifact;
		};

		struct remote_bundle
		{
			std::string_view url;
			std::string_view digest;
			std::map<std::filesystem::path, std::vector<std::byte>> mounted;
			std::map<std::filesystem::path, remote_library> resolved;
			std::set<std::filesystem::path> visiting;
		};

		const remote_library &resolve_bundled_library(remote_bundle &bundle, const std::filesystem::path &path,
			const std::vector<std::byte> &bytes, std::size_t depth)
		{
			if (const auto known = bundle.resolved.find(path); known != bundle.resolved.end())
				return known->second;
			if (!bundle.visiting.insert(path).second)
				throw std::runtime_error("cyclic embedded binary module import");
			auto library = embed_remote_library(bytes, sha256(bytes), bundle, path, depth);
			const auto result = bundle.resolved.emplace(path, std::move(library)).first;
			bundle.visiting.erase(path);
			return result->second;
		}

		remote_library embed_remote_library(const std::vector<std::byte> &bytes, const std::string &digest,
			remote_bundle &bundle, const std::filesystem::path &path, std::size_t depth)
		{
			if (depth >= 128 || _embedded_artifacts.size() >= 512)
				throw std::runtime_error("remote binary module dependency limit exceeded");
			std::size_t decoded_size;
			auto artifact = module::load_from_memory(bytes, &decoded_size);
			if (!artifact || artifact->_version != module_version || module_function_record(*artifact, entry_section_name) ||
				!module_function_record(*artifact, module_initializer_section_name))
				throw std::runtime_error("invalid or unsupported remote xlang library module");
			if (decoded_size > 4 * module::max_file_size - _remote_decoded_size)
				throw std::runtime_error("remote binary module graph exceeds 64 MiB");
			_remote_decoded_size += decoded_size;
			for (const auto &entry : artifact->_custom.entries)
				if (entry.name == foreign_functions_section_name || entry.name == static_foreign_functions_section_name)
					throw std::runtime_error("remote binary modules cannot bind native libraries");

			auto published = read_embedded_libraries(*artifact);
			for (auto &[name, payload] : published)
			{
				const auto location = (path.parent_path() / utf8_path(name)).lexically_normal();
				const auto [existing, added] = bundle.mounted.try_emplace(location, std::move(payload));
				if (!added && existing->second != payload)
					throw std::runtime_error("conflicting bundled remote library '" + name + "'");
			}
			const auto original_paths = read_embedded_import_paths(*artifact);
			const auto requirements = read_version_requirements(*artifact);
			auto identity = std::string(bundle.url) + "\n" + digest;
			if (!path.empty())
			{
				const auto name = path.generic_u8string();
				identity += "\n" + std::string(bundle.digest) + "\n";
				identity.append(name.begin(), name.end());
			}
			embedded_import_paths paths;
			for (const auto &entry : artifact->_import.modules)
			{
				const auto &dependency = artifact->_string.strings.at(entry.name);
				const auto redirect = original_paths.find(dependency);
				const auto relative = relative_module_path(dependency);
				const auto location = (path.parent_path() /
					(redirect == original_paths.end() ? relative : relative_module_path(redirect->second))).lexically_normal();
				const auto bundled = bundle.mounted.find(location);
				if (bundled == bundle.mounted.end() && (!path.empty() || redirect != original_paths.end()))
					throw std::runtime_error("missing bundled remote library '" + dependency + "'");
				const auto &child = bundled == bundle.mounted.end()
					? download_library(dependency, bundle.url, depth + 1)
					: resolve_bundled_library(bundle, location, bundled->second, depth + 1);
				const auto version = read_library_version(*child.artifact);
				const auto [first, last] = requirements.equal_range(dependency);
				for (auto required = first; required != last; ++required)
					if (!library_version_matches(version, required->second))
						throw std::runtime_error("remote binary dependency '" + dependency + "' requires version '" +
							required->second + "', found '" + (version.empty() ? "unversioned" : version) + "'");
				const auto basename = child.name.substr(child.name.rfind('/') + 1);
				paths.emplace(dependency, basename);
				identity += "\n" + basename;
			}
			write_embedded_libraries(*artifact, {});
			write_embedded_import_paths(*artifact, paths);
			auto payload = paths.empty() && published.empty() ? bytes : module::save_to_memory(*artifact);
			if (payload.size() > module::max_file_size - _embedded_size)
				throw std::runtime_error("embedded remote binary modules exceed 16 MiB");
			if (_embedded_artifacts.size() >= 512)
				throw std::runtime_error("remote binary module dependency limit exceeded");
			auto name = ".xlang-embedded/" + sha256(std::as_bytes(std::span(identity))) + ".xmod";
			_embedded_size += payload.size();
			_embedded.emplace(name, std::move(payload));
			_embedded_artifacts.emplace((_module_directory / utf8_path(name)).lexically_normal(), artifact);
			return {std::move(name), digest, std::move(artifact)};
		}

		const remote_library &download_library(std::string_view reference, std::string_view base, std::size_t depth,
			std::string_view expected = {}, std::string_view package_hash = {})
		{
			const auto address = binary_module_url(reference, base);
			auto known = _remote_libraries.find(address);
			if (known == _remote_libraries.end())
			{
				if (depth >= 128 || _embedded_artifacts.size() >= 512)
					throw std::runtime_error("remote binary module dependency limit exceeded");
				if (!_remote_visiting.insert(address).second)
					throw std::runtime_error("cyclic remote binary module import");
				auto downloaded = fetch_binary_module(address, module::max_file_size - _embedded_size);
				const bool redirected_request = downloaded.url != address;
				if (redirected_request && !_remote_visiting.insert(downloaded.url).second)
					throw std::runtime_error("cyclic remote binary module import");
				const auto digest = sha256(downloaded.bytes);
				if (_environment && _environment->record_dependency)
					_environment->record_dependency("binary", address + "\n" + downloaded.url, digest);
				if ((!expected.empty() && expected != digest) || (!package_hash.empty() && package_hash != digest))
					throw std::runtime_error("remote binary module SHA-256 mismatch");
				if (const auto redirected = _remote_libraries.find(downloaded.url); redirected != _remote_libraries.end())
				{
					if (redirected->second.digest != digest)
						throw std::runtime_error("remote binary module changed during compilation");
					known = _remote_libraries.emplace(address, redirected->second).first;
				}
				else
				{
					remote_bundle bundle{downloaded.url, digest};
					auto library = embed_remote_library(downloaded.bytes, digest, bundle, {}, depth);
					known = _remote_libraries.emplace(address, std::move(library)).first;
					_remote_libraries.try_emplace(downloaded.url, known->second);
				}
				_remote_visiting.erase(address);
				if (redirected_request)
					_remote_visiting.erase(downloaded.url);
			}
			const auto &library = known->second;
			if ((!expected.empty() && expected != library.digest) || (!package_hash.empty() && package_hash != library.digest))
				throw std::runtime_error("remote binary module SHA-256 mismatch");
			return library;
		}

		source_module::binary_import load_remote_library(std::string_view reference, std::string_view base, std::size_t depth,
			std::string_view version, std::string_view package_version, const std::optional<std::string> &hash,
			std::string_view package_hash = {})
		{
			const auto expected = hash ? sha256_constraint(*hash) : std::string{};
			const auto &library = download_library(reference, base, depth, expected, package_hash);
			return load_library(_module_directory / utf8_path(library.name), depth, library.artifact.get(), version, package_version);
		}

		source_module::binary_import load_package(const import_node &import, std::size_t depth)
		{
			if (_environment)
				if (const auto found = _environment->packages.find(import.source); found != _environment->packages.end())
				{
					const auto &package = found->second;
					if (!package.url.empty())
						return load_remote_library(package.url, {}, depth, import.version, package.version, import.hash, package.hash);
					if (import.hash)
						throw std::runtime_error("hash constraints require a remote binary module or URL package");
					return load_library(package.file, depth, package.compiled, import.version, package.version);
				}
			throw std::runtime_error("package '" + import.source + "' is not a declared project dependency");
		}

		std::shared_ptr<program_node> parse(std::span<const std::byte> bytes, std::string_view name) const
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
					if (_overlay)
						throw source_diagnostic(name, token.line(), token.column(), token.value());
					logger::log_error("scan", token.value(), {std::string(name), token.line(), token.column()});
					throw diagnostics_reported{};
				}
			}
			std::erase_if(tokens, [](const token &token) { return token.is_comment(); });

			parser parser(_overlay ? parser::error_handler([](const token &where, std::string_view message) {
				throw source_diagnostic(where.path(), where.line(), where.column(), message);
			}) : parser::error_handler{});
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
			resolve_imports(index, path, {}, depth, library.embedded_paths);
			auto self = std::make_shared<import_node>(1, 1);
			self->import_type = import_t::module_;
			self->source = runtime_path;
			program->nodes.insert(program->nodes.begin(), std::move(self));
			_sources[index].binary_libraries.emplace("", source_module::binary_import{runtime_path, library.exports});
		}

		std::size_t load_file(const std::filesystem::path &file, std::string_view name, std::size_t depth, bool standard = false)
		{
			const auto canonical = source_path(file);
			if (_environment && !standard)
				require_path_within(canonical, _environment->source_boundary);
			if (!_overlay)
				return load_source(canonical, {}, std::string(name), depth);
			const auto key = canonical.generic_u8string();
			return load_source(canonical, {}, std::string(key.begin(), key.end()), depth);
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
				if (_environment && _environment->record_dependency)
					_environment->record_dependency("source", url + "\n" + downloaded.url, sha256(downloaded.bytes));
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
			{
				const auto buffer = _overlay ? (*_overlay)(path) : std::nullopt;
				if (buffer)
				{
					const auto contents = std::as_bytes(std::span(buffer->data(), buffer->size()));
					bytes.assign(contents.begin(), contents.end());
				}
				else
					bytes = read_file(path);
			}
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
			std::erase_if(program->nodes, [this](const auto &node) {
				const auto *import = dynamic_cast<const import_node *>(node.get());
				return import && !matches_target(*import, _target);
			});
			_sources.push_back({program, {}, {}, {}, remote});
			resolve_imports(index, path, url, depth);
			if (index == 0 && _export_templates)
				_sources[index].template_source = export_template_source(_sources[index], bytes);
			_visiting.erase(index);
			return index;
		}

		void import_native(std::size_t index, const import_node &import, const std::filesystem::path &source,
			foreign_library_import library)
		{
			if (!import.header)
			{
				_sources[index].foreign_libraries.emplace(import.alias, std::move(library));
				return;
			}

			if (source.empty()) throw std::runtime_error("C header imports require a local source file");
			if (import.header->empty() || import.header->find('\0') != std::string::npos)
				throw std::runtime_error("invalid C header path");
			const auto relative_header = utf8_path(*import.header);
			if (relative_header.has_root_path() || relative_header.extension() != ".h")
				throw std::runtime_error("expected a relative path to a .h header");
			const auto header = std::filesystem::canonical(source.parent_path() / relative_header);
			if (_environment) require_path_within(header, _environment->source_boundary);
			const auto identity = std::tuple{header, import.source, import.import_type};
			if (const auto found = _headers.find(identity); found != _headers.end())
			{
				_sources[index].dependencies.emplace(import.alias, found->second);
				return;
			}
			if (std::filesystem::file_size(header) > module::max_file_size)
				throw std::runtime_error("C header exceeds 16 MiB");
			const auto declarations = bind_c_header(header, _target ? std::string_view(_target->triple) : std::string_view{});
			if (_environment)
				for (const auto &include : declarations.user_includes)
					require_path_within(include, _environment->source_boundary);
			const auto bytes = std::as_bytes(std::span<const char>(declarations.source.data(), declarations.source.size()));
			if (bytes.size() > module::max_file_size - _source_bytes)
				throw std::runtime_error("source files exceed 16 MiB in total");
			_source_bytes += bytes.size();
			if (_fingerprint)
			{
				_fingerprint->add("C header bindings");
				_fingerprint->add_path(header);
				_fingerprint->add(import.source);
				_fingerprint->add(bytes);
			}
			const auto name = header.generic_u8string();
			const auto program = parse(bytes, std::string(name.begin(), name.end()) + " (" + import.source + ")");
			const auto dependency = _sources.size();
			_sources.push_back({program, {}, {}, {}, false});
			_sources.back().foreign_libraries.emplace("__c_header_library", std::move(library));
			_headers.emplace(identity, dependency);
			_sources[index].dependencies.emplace(import.alias, dependency);
		}

		void resolve_imports(std::size_t index, const std::filesystem::path &path, std::string_view url, std::size_t depth,
			const embedded_import_paths &embedded_paths = {})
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
					if (import->hash && import->import_type != import_t::module_ && import->import_type != import_t::package_)
						throw std::runtime_error("hash constraints require a remote binary module or URL package");
					if (import->header && import->import_type != import_t::dynamic_ && import->import_type != import_t::static_)
						throw std::runtime_error("C headers require a dynamic or static library import");
					if (_overlay && (import->import_type == import_t::package_ || import->source.find("://") != std::string::npos))
					{
						_sources[index].unresolved_editor_imports = true;
						continue;
					}
					if (import->import_type == import_t::module_)
					{
						const auto remote_binary = remote || import->source.find("://") != std::string::npos;
						if (import->hash && !remote_binary)
							throw std::runtime_error("hash constraints require a remote binary module or URL package");
						const auto embedded = embedded_paths.find(import->source);
						auto dependency = remote_binary
							? load_remote_library(import->source, url, depth + 1, import->version, {}, import->hash)
							: load_library((path.parent_path() / relative_module_path(
								embedded == embedded_paths.end() ? import->source : embedded->second)).lexically_normal(),
								depth + 1, nullptr, import->version);
						if (dependency.template_scope)
							_sources[index].dependencies.emplace(import->alias, *dependency.template_scope);
						_sources[index].binary_libraries.emplace(import->alias, std::move(dependency));
						continue;
					}
					if (import->import_type == import_t::package_)
					{
						auto dependency = load_package(*import, depth + 1);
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
						if (_environment)
							require_path_within(_module_directory / path, _environment->source_boundary);
						import_native(index, *import, path, foreign_library_import{import->source, false});
						continue;
					}
					if (import->import_type == import_t::static_)
					{
						if (!valid_static_library_name(import->source))
							throw std::runtime_error("expected a static library name with letters, digits, underscores or hyphens");
						import_native(index, *import, path, foreign_library_import{import->source, true});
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
						const auto dependency = load_file(resolved, std::string(utf8.begin(), utf8.end()), depth + 1, true);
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
					throw source_diagnostic(name, import->line(), import->column(),
						std::format("import '{}': {}", import->source, error.what()));
				}
			}
		}

		std::map<std::string, std::size_t> _locations;
		std::map<std::tuple<std::filesystem::path, std::string, import_t>, std::size_t> _headers;
		std::set<std::size_t> _visiting;
		embedded_libraries &_embedded;
		std::size_t _embedded_size = 0;
		std::size_t _remote_decoded_size = 0;
		std::map<std::string, remote_library> _remote_libraries;
		std::map<std::filesystem::path, std::shared_ptr<module>> _embedded_artifacts;
		std::map<std::filesystem::path, std::vector<std::byte>> _local_bundles;
		std::set<std::string> _remote_visiting;
		const module_environment *_environment;
		build_fingerprint *_fingerprint;
		bool _export_templates;
		const compile_target *_target;
		const source_overlay *_overlay;
		std::filesystem::path _module_directory;
		module_type_pool _export_types;
		std::map<std::filesystem::path, library_record> _library_exports;
		std::vector<source_module> _sources;
		std::size_t _source_bytes = 0;
	};
}

std::vector<x::source_module> x::load_source_modules(const std::filesystem::path &root, std::string_view display_name,
	embedded_libraries &embedded, const module_environment *environment, build_fingerprint *fingerprint, bool export_templates,
	const compile_target *target, const source_overlay *overlay)
try
{
	return source_loader(embedded, environment, fingerprint, export_templates, target, overlay).load(root, display_name);
}
catch (const diagnostics_reported &)
{
	return {};
}
