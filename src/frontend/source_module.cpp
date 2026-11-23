#include "source_module.h"

#include <algorithm>
#include <format>
#include <set>
#include <stdexcept>

#include "common/bytecode.h"
#include "common/module_file.h"
#include "logger.h"
#include "parser.h"
#include "scanner.h"

namespace
{
	using namespace x;

	struct diagnostics_reported {};

	class source_loader
	{
	public:
		std::vector<source_module> load(const std::filesystem::path &root, std::string_view name)
		{
			_root_directory = std::filesystem::canonical(root).parent_path();
			load_file(root, name, 0);
			return std::move(_sources);
		}

	private:
		struct file_record
		{
			std::size_t index;
			bool visiting;
		};

		source_module::binary_import load_library(const std::filesystem::path &directory, std::string_view name)
		{
			const auto path = (directory / relative_module_path(name)).lexically_normal();
			const auto file = std::filesystem::canonical(path);
			const auto relative = path.lexically_relative(_root_directory);
			if (relative.empty())
				throw std::runtime_error("cannot describe a module path relative to the root source");
			auto &exports = _library_exports[file];
			if (!exports)
			{
				const auto compiled = module::load_from_memory(read_file(file));
				if (!compiled || compiled->_version != module_version)
					throw std::runtime_error("invalid or unsupported xlang library module");
				exports = std::make_shared<const module_library_interface>(module_interface_reader(*compiled, _export_types).exports());
			}
			const auto utf8 = relative.generic_u8string();
			return {std::string(utf8.begin(), utf8.end()), file, exports};
		}

		static std::shared_ptr<program_node> parse(const std::vector<std::byte> &bytes, std::string_view name)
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

		std::size_t load_file(const std::filesystem::path &file, std::string_view name, std::size_t depth)
		{
			if (depth >= 128)
				throw std::runtime_error("source import nesting limit exceeded");
			const auto path = std::filesystem::canonical(file);
			if (const auto known = _files.find(path); known != _files.end())
			{
				if (known->second.visiting)
					throw std::runtime_error("cyclic source import");
				return known->second.index;
			}

			const auto bytes = read_file(path);
			if (bytes.size() > module::max_file_size - _source_bytes)
				throw std::runtime_error("source files exceed 16 MiB in total");
			_source_bytes += bytes.size();

			const auto index = _sources.size();
			const auto record = _files.emplace(path, file_record{index, true}).first;
			const auto program = parse(bytes, name);
			_sources.push_back({program, {}, {}, {}});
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
					if (!import->version.empty() || import->arch != arch_t::none || import->platform != platform_t::none)
						throw std::runtime_error("import version, architecture and platform filters are not supported");
					if (import->import_type == import_t::module_)
					{
						_sources[index].binary_libraries.emplace(import->alias, load_library(path.parent_path(), import->source));
						continue;
					}
					if (import->import_type == import_t::dynamic_)
					{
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
					if (import->source == "std.io" || import->source == "std.async")
						continue;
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

			record->second.visiting = false;
			return index;
		}

		std::map<std::filesystem::path, file_record> _files;
		std::filesystem::path _root_directory;
		module_type_pool _export_types;
		std::map<std::filesystem::path, std::shared_ptr<const module_library_interface>> _library_exports;
		std::vector<source_module> _sources;
		std::size_t _source_bytes = 0;
	};
}

std::vector<x::source_module> x::load_source_modules(const std::filesystem::path &root, std::string_view display_name)
try
{
	return source_loader().load(root, display_name);
}
catch (const diagnostics_reported &)
{
	return {};
}
