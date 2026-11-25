#include "project.h"
#include "git_dependency.h"

#include <stdexcept>
#include <set>

#include "common/bytecode.h"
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
		project_config run(const path &manifest, bool check_only, bool native, std::string_view target)
		{
#ifdef XLANG_ENABLE_AOT
			if (!target.empty()) _target = select_compile_target(target);
#else
			if (native) throw std::runtime_error("native project compilation requires a build with XLANG_ENABLE_AOT");
#endif
			const auto &root = compile_project(manifest, false, {}, 0, check_only);
			for (const auto *project : _pending)
			{
				const auto &output = project->config.output;
				validate_output(*project->artifact, output);
				if (_prebuilt.contains(std::filesystem::weakly_canonical(output)))
					throw std::runtime_error("project output refers to a precompiled dependency '" + display(output) + "'");
			}
#ifdef XLANG_ENABLE_AOT
			if (native) return emit_native_project(root);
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
			return root.config;
		}

	private:
		struct project_node
		{
			project_config config;
			std::optional<compiled_module> artifact;
		};

#ifdef XLANG_ENABLE_AOT
		project_config emit_native_project(const project_node &root) const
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
				_target ? std::string_view(_target->triple) : std::string_view{});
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
				binary = module::load_from_memory(read_file(key));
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
						const auto repository = checkout_git_dependency(dependency, cache);
						const auto &lib = compile_project(repository / dependency.manifest, true,
							dependency.version, depth + 1, check_only, repository);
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

		std::optional<compile_target> _target;
		std::map<path, project_node> _projects;
		std::set<path> _outputs;
		std::map<path, std::shared_ptr<module>> _prebuilt;
		std::vector<const project_node *> _pending;
	};
}

x::project_config x::build_project(const std::filesystem::path &manifest, bool check_only, bool native,
	std::string_view target)
{
	return project_build().run(manifest, check_only, native, target);
}
