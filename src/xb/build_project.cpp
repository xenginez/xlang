#include "project.h"
#include "dependency_lock.h"
#include "git_dependency.h"

#include <stdexcept>
#include <set>

#include "common/bytecode.h"
#include "common/digest.h"
#include "common/embedded_library.h"
#include "common/library_version.h"
#include "common/module_file.h"
#include "common/module_interface.h"
#include "frontend/compiler.h"
#ifdef XLANG_ENABLE_AOT
#include "runtime/jit_compiler.h"
#include "runtime/loader.h"
#endif

namespace
{
	using namespace x;
	using path = std::filesystem::path;

	std::string display(const path &file)
	{
		const auto utf8 = file.generic_u8string();
		return {utf8.begin(), utf8.end()};
	}

	class project_build
	{
	public:
		project_build(const path &manifest, dependency_lock_mode lock)
			: _root(manifest.parent_path()), _lock(manifest, lock), _lock_mode(lock) {}

		project_config run(const path &manifest, bool check_only, bool native, std::string_view target, bool with_vm)
		{
#ifdef XLANG_ENABLE_AOT
			if (!target.empty()) _target = select_compile_target(target);
#else
			if (native) throw std::runtime_error("native project compilation requires a build with XLANG_ENABLE_AOT");
#endif
			const auto &root = compile_project(manifest, false, {}, 0, check_only);
			if (_lock_mode != dependency_lock_mode::off)
				record_binary_dependencies();
			_lock.verify();
			for (const auto *project : _pending)
			{
				const auto &output = project->config.output;
				validate_output(*project->artifact, output);
				if (_prebuilt.contains(std::filesystem::weakly_canonical(output)))
					throw std::runtime_error("project output refers to a precompiled dependency '" + display(output) + "'");
			}
#ifdef XLANG_ENABLE_AOT
			if (native)
			{
				auto config = emit_native_project(root, with_vm);
				_lock.write();
				return config;
			}
#endif
			if (!check_only)
				for (const auto *project : _pending)
				{
					if (project->artifact->reused)
						continue;
					const auto &output = project->config.output;
					std::filesystem::create_directories(output.parent_path());
					write_module_file(output, project->artifact->bytecode);
				}
			_lock.write();
			return root.config;
		}

	private:
		struct project_node
		{
			project_config config;
			std::optional<compiled_module> artifact;
		};

		struct binary_graph
		{
			std::map<path, const module *> projects;
			std::map<path, std::vector<std::byte>> bundled;
			std::set<path> visited;
			std::size_t decoded = 0;
		};

		void record_binary_dependencies()
		{
			binary_graph graph;
			for (const auto *project : _pending)
				graph.projects.emplace(std::filesystem::weakly_canonical(project->config.output), &project->artifact->bytecode);
			for (const auto *project : _pending)
				record_binary_imports(project->artifact->bytecode, project->config.output, graph, 0);
		}

		void record_binary_imports(const module &source, const path &origin, binary_graph &graph, unsigned depth)
		{
			for (auto &[name, bytes] : read_embedded_libraries(source))
			{
				const auto location = (origin.parent_path() / utf8_path(name)).lexically_normal();
				const auto [record, added] = graph.bundled.try_emplace(location, std::move(bytes));
				if (!added && record->second != bytes)
					throw std::runtime_error("conflicting embedded library '" + name + "'");
			}
			const auto redirects = read_embedded_import_paths(source);
			for (const auto &entry : source._import.modules)
			{
				const auto &name = source._string.strings.at(entry.name);
				const auto redirect = redirects.find(name);
				const auto dependency = (origin.parent_path() /
					relative_module_path(redirect == redirects.end() ? name : redirect->second)).lexically_normal();
				const auto bundled = graph.bundled.find(dependency);
				if (redirect != redirects.end() && bundled == graph.bundled.end())
					throw std::runtime_error("missing embedded dependency '" + name + "'");
				const auto key = bundled == graph.bundled.end() ? std::filesystem::weakly_canonical(dependency) : dependency;
				if (graph.projects.contains(key) || !graph.visited.insert(key).second)
					continue;
				if (depth >= 128 || graph.visited.size() > 512)
					throw std::runtime_error("binary dependency lock graph exceeds the module dependency limit");
				if (bundled != graph.bundled.end())
				{
					std::size_t bytes = 0;
					const auto library = module::load_from_memory(bundled->second, &bytes);
					if (!library || library->_version != module_version || bytes > 4 * module::max_file_size - graph.decoded)
						throw std::runtime_error("invalid or oversized embedded module dependency '" + name + "'");
					graph.decoded += bytes;
					record_binary_imports(*library, dependency, graph, depth + 1);
				}
				else
					record_binary_imports(*read_prebuilt(dependency), dependency, graph, depth + 1);
			}
		}

		void record_dependency(std::string_view kind, std::string_view location, std::string_view identity)
		{
			if (kind == "file")
			{
				const auto absolute = utf8_path(location);
				const std::string *repository = nullptr;
				path repository_file;
				std::size_t longest = 0;
				for (const auto &[checkout, id] : _git_checkouts)
				{
					const auto relative = absolute.lexically_relative(checkout);
					if (!relative.empty() && *relative.begin() != ".." && checkout.native().size() > longest)
					{
						longest = checkout.native().size();
						repository = &id;
						repository_file = relative;
					}
				}
				if (repository)
				{
					_lock.record(kind, "git/" + *repository + "/" + display(repository_file), identity);
					return;
				}
				const auto relative = absolute.lexically_relative(_root);
				_lock.record(kind, display(relative.empty() ? absolute : relative), identity);
			}
			else
				_lock.record(kind, location, identity);
		}

#ifdef XLANG_ENABLE_AOT
		project_config emit_native_project(const project_node &root, bool with_vm) const
		{
			if (root.config.library) throw std::runtime_error("native project builds require an executable project");
			auto config = root.config;
#ifdef _WIN32
			const auto host_extension = ".obj";
#else
			const auto host_extension = ".o";
#endif
			config.output.replace_extension(_target ? _target->object_extension() : host_extension);
			validate_output(*root.artifact, config.output);
			const auto &bytecode = root.artifact->bytecode;
			std::shared_ptr<module> linked;
			if (!bytecode._import.modules.empty())
			{
				std::map<path, const module *> artifacts;
				for (const auto *dependency : _pending)
					if (dependency->config.library)
						artifacts.emplace(std::filesystem::weakly_canonical(dependency->config.output), &dependency->artifact->bytecode);
				linked = load_module(module::save_to_memory(bytecode), root.config.output, nullptr, &artifacts);
			}
			const auto object = emit_native_object(linked ? *linked : bytecode,
				_target ? std::string_view(_target->triple) : std::string_view{}, with_vm);
			std::filesystem::create_directories(config.output.parent_path());
			write_file_atomically(config.output, object);
			return config;
		}
#endif

		const module *read_prebuilt(const path &file)
		{
			const auto key = std::filesystem::canonical(file);
			auto &binary = _prebuilt[key];
			if (!binary)
			{
				const auto bytes = read_file(key);
				if (_lock_mode != dependency_lock_mode::off)
					record_dependency("file", display(key), sha256(bytes));
				std::size_t decoded = 0;
				binary = module::load_from_memory(bytes, &decoded);
				if (_lock_mode != dependency_lock_mode::off)
				{
					if (_prebuilt.size() > 512 || decoded > 4 * module::max_file_size - _prebuilt_decoded)
						throw std::runtime_error("precompiled dependency lock graph exceeds the module dependency limit");
					_prebuilt_decoded += decoded;
				}
				if (!binary || binary->_version != module_version || module_function_record(*binary, entry_section_name) ||
					!module_function_record(*binary, module_initializer_section_name))
					throw std::runtime_error("expected a compiled library module at '" + display(file) + "'");
			}
			return binary.get();
		}

		const project_node &compile_project(const path &file, bool is_dependency, std::string_view version, unsigned depth,
			bool check_only, const path &checkout = {})
		{
			const auto manifest = std::filesystem::canonical(file);
			require_path_within(manifest, checkout);
			const auto [record, fresh] = _projects.try_emplace(manifest);
			auto &node = record->second;
			if (!fresh && !node.artifact)
				throw std::runtime_error("cyclic project dependency through '" + display(manifest) + "'");
			if (fresh)
			{
				if (depth >= 128 || _projects.size() > 512)
					throw std::runtime_error("project dependency limit exceeded");
				node.config = load_project(manifest, display(manifest));
			}
			if (is_dependency && !node.config.library)
				throw std::runtime_error("dependency '" + display(manifest) + "' must build a library");
			if (!library_version_matches(node.config.version, version))
				throw std::runtime_error("dependency '" + display(manifest) + "' requires version '" + std::string(version) +
					"', found '" + node.config.version + "'");
			const auto &config = node.config;
			require_path_within(config.input, checkout);
			require_path_within(config.output, checkout);
			if (!fresh)
				return node;
			if (!_outputs.insert(std::filesystem::weakly_canonical(config.output)).second)
				throw std::runtime_error("multiple projects write the same output '" + display(config.output) + "'");
			module_environment environment{.directory = config.output.parent_path(), .source_boundary = checkout};
			if (_lock_mode != dependency_lock_mode::off)
				environment.record_dependency = [this](auto kind, auto location, auto identity) {
					record_dependency(kind, location, identity);
				};
			for (const auto &[name, dependency] : config.dependencies)
			{
				try
				{
					if (!dependency.url.empty())
						environment.packages.emplace(name, package_module{
							.version = dependency.version, .url = dependency.url, .hash = dependency.hash});
					else if (!dependency.git.empty())
					{
						const auto cache = config.output.parent_path() / ".xlang-git";
						require_path_within(cache, checkout);
						auto identity = dependency.git + "\n" + dependency.tag + "\n" + dependency.revision +
							"\n" + display(dependency.manifest);
						if (dependency.tag.empty() && dependency.revision.empty())
							identity += "\n" + dependency.version;
						const auto repository = checkout_git_dependency(dependency, cache, _lock.expected("git", identity));
						_lock.record("git", identity, repository.revision);
						if (_lock_mode != dependency_lock_mode::off)
						{
							const auto source = dependency.git + "\n" + repository.revision;
							_git_checkouts.try_emplace(repository.path, sha256(std::as_bytes(std::span(source))));
						}
						const auto &lib = compile_project(repository.path / dependency.manifest, true,
							dependency.version, depth + 1, check_only, repository.path);
						if (!repository.advertised_version.empty() && lib.config.version != repository.advertised_version)
							throw std::runtime_error("Git tag advertises version '" + repository.advertised_version +
								"', found '" + lib.config.version + "' in the project");
						environment.packages.emplace(name, package_module{lib.config.output, &lib.artifact->bytecode, dependency.version});
					}
					else if (dependency.file.extension() == ".xproj")
					{
						const auto &lib = compile_project(dependency.file, true, dependency.version, depth + 1, check_only, checkout);
						environment.packages.emplace(name, package_module{lib.config.output, &lib.artifact->bytecode, dependency.version});
					}
					else
					{
						require_path_within(dependency.file, checkout);
						const auto *prebuilt = read_prebuilt(dependency.file);
						const auto version = read_library_version(*prebuilt);
						if (!library_version_matches(version, dependency.version))
							throw std::runtime_error("dependency requires version '" + dependency.version + "', found '" +
								(version.empty() ? "unversioned" : version) + "'");
						environment.packages.emplace(name, package_module{dependency.file, prebuilt, dependency.version});
					}
				}
				catch (const std::exception &error)
				{
					throw std::runtime_error("in dependency '" + name + "' of '" + config.name + "': " + error.what());
				}
			}
			for (const auto &[definition, dependency] : _projects)
				if (dependency.artifact && dependency.config.library)
					environment.artifacts.emplace(std::filesystem::weakly_canonical(dependency.config.output),
						&dependency.artifact->bytecode);
			node.artifact = compile_source(config.input, display(config.input),
				{.library = config.library, .entry = config.entry, .environment = &environment,
				 .previous_output = check_only ? nullptr : &config.output,
				 .library_version = config.library ? std::string_view(config.version) : std::string_view{},
				 .target = _target ? &*_target : nullptr});
			if (!node.artifact)
				throw std::runtime_error("could not compile project '" + config.name + "'");
			_pending.push_back(&node);
			return node;
		}

		path _root;
		dependency_lock _lock;
		dependency_lock_mode _lock_mode;
		std::optional<compile_target> _target;
		std::map<path, std::string> _git_checkouts;
		std::map<path, project_node> _projects;
		std::set<path> _outputs;
		std::map<path, std::shared_ptr<module>> _prebuilt;
		std::size_t _prebuilt_decoded = 0;
		std::vector<const project_node *> _pending;
	};
}

x::project_config x::build_project(const std::filesystem::path &manifest, bool check_only, bool native,
	std::string_view target, dependency_lock_mode lock, bool with_vm)
{
	const auto resolved = std::filesystem::canonical(manifest);
	return project_build(resolved, lock).run(resolved, check_only, native, target, with_vm);
}
