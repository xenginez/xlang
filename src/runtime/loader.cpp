#include "loader.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>

#include "common/bytecode.h"
#include "common/embedded_library.h"
#include "common/library_version.h"
#include "common/module_file.h"
#include "common/module_interface.h"

namespace
{
	using namespace x;
	using opcode = bytecode_t;
	using fs_path = std::filesystem::path;

	std::shared_ptr<module> decode_module(const std::vector<std::byte> &bytes, std::size_t *decoded_size)
	{
		auto mod = module::load_from_memory(bytes, decoded_size);
		if (!mod)
			throw std::runtime_error("invalid or truncated xlang module");
		return mod;
	}

	std::string generic_utf8(const fs_path &path)
	{
		const auto text = path.generic_u8string();
		return {text.begin(), text.end()};
	}

	struct index_range
	{
		std::uint32_t first;
		std::size_t count;
		const std::map<std::uint32_t, std::uint32_t> *aliases = nullptr;

		std::uint32_t operator()(std::uint32_t index) const
		{
			if (index >= count)
				throw std::runtime_error("invalid module section index during linking");
			if (aliases)
				if (const auto found = aliases->find(index); found != aliases->end())
					return found->second;
			return first + index;
		}

		std::uint32_t optional(std::uint32_t index) const
		{
			return index == no_module_index ? index : (*this)(index);
		}
	};

	template <typename T>
	index_range index_of(const std::vector<T> &target, const std::vector<T> &input)
	{
		return {static_cast<std::uint32_t>(target.size()), input.size()};
	}

	template <typename T>
	void append(std::vector<T> &target, std::vector<T> &input)
	{
		target.insert(target.end(), std::make_move_iterator(input.begin()), std::make_move_iterator(input.end()));
	}

	struct module_indices
	{
		struct type_indices
		{
			std::vector<std::uint32_t> values;
			std::uint32_t operator()(std::uint32_t index) const { return values.at(index); }
			std::uint32_t optional(std::uint32_t index) const { return index == no_module_index ? index : (*this)(index); }
		};
		index_range strings;
		type_indices types;
		index_range functions, code, tables, globals, members;
	};

	void remap(std::vector<std::uint32_t> &list, const auto &indices)
	{
		for (auto &id : list)
			id = indices(id);
	}

	void relocate_type(module::type_section::entry &entry, const module_indices &indices)
	{
		using types = module::type_section;
		std::visit([&](auto &type) {
			using T = std::decay_t<decltype(type)>;
			if constexpr (requires { type.name; })
				type.name = indices.strings(type.name);
			if constexpr (std::is_same_v<T, types::using_type> || std::is_same_v<T, types::array_type>)
				type.type_index = indices.types(type.type_index);
			else if constexpr (std::is_same_v<T, types::class_type>)
			{
				type.vtable = indices.tables.optional(type.vtable);
				type.base_index = indices.types.optional(type.base_index);
				remap(type.interface_indices, indices.types);
				remap(type.global_indices, indices.globals);
				remap(type.member_indices, indices.members);
			}
			else if constexpr (std::is_same_v<T, types::tuple_type>)
				remap(type.element_types, indices.types);
			else if constexpr (std::is_same_v<T, types::struct_type>)
			{
				type.owner = indices.strings.optional(type.owner);
				type.symbol = indices.strings(type.symbol);
				for (auto &field : type.fields)
					field.name = indices.strings(field.name);
				remap(type.element_types, indices.types);
			}
			else if constexpr (std::is_same_v<T, types::function_type>)
			{
				remap(type.params, indices.types);
				remap(type.results, indices.types);
			}
			else if constexpr (std::is_same_v<T, types::interface_type>)
				remap(type.function_indices, indices.functions);
			else if constexpr (std::is_same_v<T, types::task_type>)
				type.result = indices.types.optional(type.result);
			else if constexpr (std::is_same_v<T, types::generator_type>)
				type.element = indices.types(type.element);
		}, entry.info);
	}

	void replace_word(std::vector<std::byte> &code, int position, std::uint32_t value)
	{
		for (unsigned byte = 0; byte < sizeof(value); ++byte)
			code[position + byte] = static_cast<std::byte>((value >> (byte * 8)) & 0xff);
	}

	void relocate_code(std::vector<std::byte> &code, const module_indices &indices,
		const std::map<std::uint32_t, std::uint32_t> &imported_globals)
	{
		for (int pc = bytecode_header_size; static_cast<std::size_t>(pc) < code.size();)
		{
			const auto position = pc + 1;
			const auto inst = decode_instruction(code, pc);
			switch (inst.op)
			{
			case opcode::call_std_:
				replace_word(code, position + sizeof(std::uint32_t), indices.types.optional(inst.extra));
				break;
			case opcode::ldc_str_: case opcode::ld_dynamic_field_: case opcode::st_dynamic_field_:
				replace_word(code, position, indices.strings(inst.operand));
				break;
			case opcode::ldglobal_: case opcode::stglobal_:
			{
				const auto imported = imported_globals.find(inst.operand);
				replace_word(code, position, imported == imported_globals.end() ? indices.globals(inst.operand) : imported->second);
				break;
			}
			case opcode::ldfield_: case opcode::stfield_:
				replace_word(code, position, indices.members(inst.operand));
				break;
			case opcode::spawn_task_: case opcode::spawn_method_: case opcode::newclosure_:
			case opcode::new_generator_: case opcode::new_async_generator_:
				replace_word(code, position + sizeof(inst.operand), indices.types(inst.extra));
				[[fallthrough]];
			case opcode::call_: case opcode::callvirt_: case opcode::callinterface_:
				replace_word(code, position, indices.functions(inst.operand));
				break;
			case opcode::cast_: case opcode::newobj_: case opcode::newarr_: case opcode::newtuple_:
			case opcode::isinst_: case opcode::trycast_: case opcode::dynamic_as_: case opcode::dynamic_is_:
			case opcode::dynamic_cast_: case opcode::call_indirect_: case opcode::exception_matches_:
			case opcode::sleep_task_: case opcode::read_text_task_: case opcode::write_text_task_: case opcode::await_typed_task_:
				replace_word(code, position, indices.types(inst.operand));
				break;
			default: break;
			}
		}
	}

	void emit(std::vector<std::byte> &code, opcode op, std::uint32_t operand)
	{
		module::write_u8(code, static_cast<std::uint8_t>(op));
		module::write_u32(code, operand);
	}

	class module_linker
	{
	public:
		module_linker(fs_path root, std::size_t size, const std::map<fs_path, const module *> *artifacts)
			: _root_directory(root.parent_path()), _decoded_size(size), _artifacts(artifacts) {}

		std::shared_ptr<module> link(module &root, const fs_path &path, std::vector<fs_path> *dependencies)
		{
			const auto entry = module_function_record(root, entry_section_name);
			if (!entry || module_function_record(root, module_initializer_section_name))
				throw std::runtime_error("library module has no executable entry function");
			const auto root_key = std::filesystem::weakly_canonical(path);
			_loaded.try_emplace(root_key);
			mount_embedded(root, path);
			module_interface_reader reader(root, _type_pool, path);
			const auto imports = resolve_imports(root, path, 0, reader);
			const auto indices = append_module(root, path, imports, reader);
			for (auto &[name, data] : _metadata)
				_result->_custom.entries.push_back({name, std::move(data)});
			const auto linked_entry = append_startup(_initializers, indices.functions(*entry));
			_result->_custom.entries.push_back({std::string(entry_section_name), {}});
			module::write_u32(_result->_custom.entries.back().data, linked_entry);
			if (const auto initializer = module_function_record(root, worker_initializer_section_name))
				_initializers.push_back(indices.functions(*initializer));
			if (!_initializers.empty())
			{
				const auto startup = append_startup(std::span(_initializers).first(_initializers.size() - 1), _initializers.back());
				_result->_custom.entries.push_back({std::string(worker_initializer_section_name), {}});
				module::write_u32(_result->_custom.entries.back().data, startup);
			}
			_result->_version = module_version;
			if (dependencies)
				for (const auto &[dependency, record] : _loaded)
					if (dependency != root_key)
						dependencies->push_back(dependency);
			return std::move(_result);
		}

	private:
		using symbol_key = std::tuple<std::string, module_signature, bool>;
		struct bindings
		{
			std::map<std::uint32_t, std::pair<std::uint32_t, std::size_t>> functions;
			std::map<std::uint32_t, std::uint32_t> globals;
			std::map<std::uint32_t, std::uint32_t> enums;
			std::map<std::uint32_t, std::uint32_t> structs;
			std::map<std::uint32_t, std::uint32_t> objects;
			std::map<std::uint32_t, std::uint32_t> methods;
			std::map<std::uint32_t, std::uint32_t> fields;
		};

		struct library
		{
			bool visiting = true;
			std::string version;
			std::map<symbol_key, std::uint32_t> functions;
			std::map<std::string, std::pair<module_global_signature, std::uint32_t>> globals;
			std::map<std::string, std::pair<module_type_ref, std::uint32_t>> enums;
			std::map<std::string, std::pair<module_type_ref, std::uint32_t>> structs;
			std::map<std::string, module_object_contract> objects;
		};

		const library &load_library(const fs_path &path, unsigned depth)
		{
			const auto embedded = _embedded.find(path.lexically_normal());
			const module *artifact = nullptr;
			fs_path key;
			if (embedded != _embedded.end())
				key = embedded->first;
			else
			{
				if (_artifacts)
				{
					key = std::filesystem::weakly_canonical(path);
					if (const auto known = _artifacts->find(key); known != _artifacts->end()) artifact = known->second;
				}
				if (!artifact) key = std::filesystem::canonical(path);
			}
			const auto [entry, fresh] = _loaded.try_emplace(key);
			auto &result = entry->second;
			if (!fresh)
			{
				if (result.visiting)
					throw std::runtime_error("cyclic xlang module import");
				return result;
			}
			if (depth >= 128 || _loaded.size() > 512)
				throw std::runtime_error("xlang module dependency limit exceeded");
			std::size_t size;
			auto input = embedded != _embedded.end() ? decode_module(embedded->second, &size) :
				decode_module(artifact ? module::save_to_memory(*artifact) : read_file(path), &size);
			if (size > 4 * module::max_file_size - _decoded_size)
				throw std::runtime_error("linked xlang modules exceed 64 MiB");
			_decoded_size += size;
			mount_embedded(*input, path);
			result.version = read_library_version(*input);
			module_interface_reader reader(*input, _type_pool, path);
			const auto exports = reader.exports();
			const auto imports = resolve_imports(*input, path, depth, reader);
			const auto indices = append_module(*input, path, imports, reader);
			_initializers.push_back(indices.functions(exports.initializer));
			for (const auto &symbol : exports.functions)
				result.functions.emplace(symbol_key{symbol.name, symbol.signature, symbol.is_async}, indices.functions(symbol.index));
			for (const auto &symbol : exports.globals)
			{
				if (imports.globals.contains(symbol.index))
					throw std::runtime_error("cannot re-export an imported global");
				result.globals.emplace(symbol.name, std::pair{symbol.signature, indices.globals(symbol.index)});
			}
			for (const auto &symbol : exports.enums)
				result.enums.emplace(symbol.type->enumeration->symbol, std::pair{symbol.type, indices.types(symbol.index)});
			for (const auto &[index, shape] : exports.structs)
				result.structs.emplace(shape->nominal->symbol, std::pair{shape, indices.types(index)});
			for (auto contract : exports.objects)
				if (!contract.imported)
				{
					contract.index = indices.types(contract.index);
					for (auto &method : contract.methods)
						method.index = indices.functions(method.index);
					for (auto &field : contract.fields)
						field.index = indices.members(field.index);
					const auto symbol = contract.type->nominal->symbol;
					result.objects.emplace(symbol, std::move(contract));
				}
			result.visiting = false;
			return result;
		}

		void mount_embedded(const module &input, const fs_path &path)
		{
			auto libraries = read_embedded_libraries(input);
			for (auto &[name, data] : libraries)
			{
				const auto location = (path.parent_path() / utf8_path(name)).lexically_normal();
				const auto [existing, added] = _embedded.try_emplace(location, std::move(data));
				if (!added && existing->second != data)
					throw std::runtime_error("conflicting embedded library '" + name + "'");
			}
		}

		bindings resolve_imports(const module &input, const fs_path &path, unsigned depth, module_interface_reader &reader)
		{
			if (input._version != module_version || !input._data.entries.empty())
				throw std::runtime_error("unsupported xlang module version or data section");
			bindings result;
			const auto requirements = read_version_requirements(input);
			for (const auto &import : input._import.modules)
			{
				const auto &name = input._string.strings.at(import.name);
				try
				{
					if (import.version != module_version)
						throw std::runtime_error("unsupported imported module version");
					const auto dependency = reader.dependency_path(name);
					if (reader.has_embedded_path(name) && !_embedded.contains(dependency))
						throw std::runtime_error("missing embedded library");
					const auto &symbols = load_library(dependency, depth + 1);
					const auto [first, last] = requirements.equal_range(name);
					for (auto required = first; required != last; ++required)
						if (!library_version_matches(symbols.version, required->second))
							throw std::runtime_error("library requires version '" + required->second + "', found '" +
								(symbols.version.empty() ? "unversioned" : symbols.version) + "'");
					for (const auto &item : import.entries)
					{
						using kind = module::import_section::import_t;
						const auto &symbol = input._string.strings.at(item.name);
						if (item.type == kind::type_)
						{
							if (reader.is_imported_object(item.index))
							{
								bind_object(reader.object_contract(item.index), symbols, symbol, result);
								continue;
							}
							if (reader.is_imported_struct(item.index))
							{
								const auto target = symbols.structs.find(symbol);
								if (target == symbols.structs.end() || reader.type(item.index) != target->second.first)
									throw std::runtime_error("no compatible struct export for '" + symbol + "'");
								if (!result.structs.emplace(item.index, target->second.second).second)
									throw std::runtime_error("duplicate module struct import");
								continue;
							}
							const auto target = symbols.enums.find(symbol);
							if (!reader.is_imported_enum(item.index) || target == symbols.enums.end() ||
								reader.type(item.index) != target->second.first)
								throw std::runtime_error("no compatible enum export for '" + symbol + "'");
							if (!result.enums.emplace(item.index, target->second.second).second)
								throw std::runtime_error("duplicate module enum import");
							continue;
						}
						if (item.type == kind::global_)
						{
							const auto target = symbols.globals.find(symbol);
							const auto signature = reader.global_signature(item.index);
							if (!signature || target == symbols.globals.end() || target->second.first != *signature)
								throw std::runtime_error("no compatible global export for '" + symbol + "'");
							if (!result.globals.emplace(item.index, target->second.second).second)
								throw std::runtime_error("duplicate module global import");
							continue;
						}
						if (item.type != kind::function_ && item.type != kind::async_function_)
							throw std::runtime_error("unsupported module import kind");
						const auto signature = reader.function_signature(item.index);
						const auto target = signature ? symbols.functions.find({symbol, *signature, item.type == kind::async_function_})
							: symbols.functions.end();
						if (target == symbols.functions.end())
							throw std::runtime_error("no compatible export for '" + symbol + "'");
						const auto code = input._function.entries.at(item.index).code_index;
						if (!result.functions.emplace(code, std::pair{target->second, signature->parameters.size()}).second)
							throw std::runtime_error("duplicate module function import");
					}
				}
				catch (const std::exception &error)
				{
					throw std::runtime_error("cannot link module '" + name + "': " + error.what());
				}
			}
			return result;
		}

		static void bind_object(const module_object_contract &contract, const library &dependency,
			const std::string &symbol, bindings &result)
		{
			const auto target = dependency.objects.find(symbol);
			if (target == dependency.objects.end() || !contract.same_layout(target->second))
				throw std::runtime_error(std::string(contract.type->kind == module_type_kind::class_
					? "no compatible class export for '" : "no compatible interface export for '") + symbol + "'");
			const auto &provider = target->second;
			if (!result.objects.emplace(contract.index, provider.index).second)
				throw std::runtime_error("duplicate module object import");
			for (std::size_t i = 0; i < contract.methods.size(); ++i)
				if (!result.methods.emplace(contract.methods[i].index, provider.methods[i].index).second)
					throw std::runtime_error("duplicate imported method index");
			for (std::size_t i = 0; i < contract.fields.size(); ++i)
				if (!result.fields.emplace(contract.fields[i].index, provider.fields[i].index).second)
					throw std::runtime_error("duplicate imported field index");
		}

		module_indices::type_indices type_indices_for(const module &input, const bindings &imports, module_interface_reader &reader)
		{
			const auto range = index_of(_result->_type.entries, input._type.entries);
			module_indices::type_indices indices;
			indices.values.reserve(range.count);
			for (std::uint32_t local = 0; local < range.count; ++local)
			{
				auto linked = range(local);
				if (reader.is_imported_enum(local))
				{
					const auto target = imports.enums.find(local);
					if (target == imports.enums.end())
						throw std::runtime_error("missing module enum import");
					linked = target->second;
				}
				else if (reader.is_imported_object(local))
				{
					const auto target = imports.objects.find(local);
					if (target == imports.objects.end())
						throw std::runtime_error("missing module object import");
					linked = target->second;
				}
				else if (reader.is_imported_struct(local))
				{
					const auto target = imports.structs.find(local);
					if (target == imports.structs.end())
						throw std::runtime_error("missing module struct import");
					linked = target->second;
				}
				else if (auto shape = reader.type(local); shape && shape->kind != module_type_kind::primitive)
					linked = _canonical_types.try_emplace(std::move(shape), linked).first->second;
				indices.values.push_back(linked);
			}
			return indices;
		}

		module_indices append_module(module &input, const fs_path &path, const bindings &imports, module_interface_reader &reader)
		{
			auto &out = *_result;
			const auto physical_types = index_of(out._type.entries, input._type.entries);
			module_indices indices{
				index_of(out._string.strings, input._string.strings), type_indices_for(input, imports, reader),
				index_of(out._function.entries, input._function.entries), index_of(out._code.entries, input._code.entries),
				index_of(out._vtable.entries, input._vtable.entries), index_of(out._global.entries, input._global.entries),
				index_of(out._member.entries, input._member.entries)};
			indices.functions.aliases = &imports.methods;
			indices.members.aliases = &imports.fields;
			for (auto &entry : input._type.entries)
				relocate_type(entry, indices);
			for (auto &entry : input._function.entries)
			{
				entry.type_index = indices.types(entry.type_index);
				entry.code_index = indices.code(entry.code_index);
			}
			for (auto &entry : input._vtable.entries)
			{
				entry.type_index = physical_types(entry.type_index);
				remap(entry.function_indices, indices.functions);
			}
			for (auto &entry : input._global.entries)
				entry.type_index = indices.types(entry.type_index);
			for (auto &entry : input._member.entries)
			{
				entry.name = indices.strings(entry.name);
				entry.type_index = indices.types(entry.type_index);
			}
			for (auto &entry : input._code.entries)
				relocate_code(entry.code, indices, imports.globals);
			for (const auto &[index, binding] : imports.functions)
			{
				auto &code = input._code.entries.at(index).code;
				if (code.size() != bytecode_header_size + 1 || code.back() != static_cast<std::byte>(opcode::halt_) ||
					!std::all_of(code.begin(), code.end() - 1, [](auto byte) { return byte == std::byte{}; }))
					throw std::runtime_error("invalid imported function stub");
				code.pop_back();
				for (std::uint32_t param = 0; param < binding.second; ++param)
					emit(code, opcode::ldarg_, param);
				emit(code, opcode::call_, binding.first);
				module::write_u8(code, static_cast<std::uint8_t>(opcode::ret_));
			}

			// Keep the original strings available while resolving relative native-library paths.
			out._string.strings.insert(out._string.strings.end(), input._string.strings.begin(), input._string.strings.end());
			append_metadata(input, path, indices);
			append(out._type.entries, input._type.entries);
			append(out._function.entries, input._function.entries);
			append(out._code.entries, input._code.entries);
			append(out._vtable.entries, input._vtable.entries);
			append(out._global.entries, input._global.entries);
			append(out._member.entries, input._member.entries);
			return indices;
		}

		void append_metadata(const module &input, const fs_path &path, const module_indices &indices)
		{
			const index_range physical_functions{indices.functions.first, indices.functions.count};
			std::set<std::string_view> seen;
			for (const auto &record : input._custom.entries)
			{
				const bool dynamic = record.name == foreign_functions_section_name;
				const bool foreign = dynamic || record.name == static_foreign_functions_section_name;
				const bool variadic = record.name == foreign_variadic_section_name;
				const bool threaded = record.name == foreign_threaded_section_name;
				const bool abstract = record.name == abstract_classes_section_name;
				const bool names = record.name == function_names_section_name || record.name == debug_names_section_name;
				const bool slots = record.name == debug_slots_section_name;
				const bool locations = record.name == source_locations_section_name;
				if (!foreign && !variadic && !threaded && !abstract && !names && !slots && !locations && record.name != public_fields_section_name)
					continue;
				const auto width = (locations ? 5 : slots ? 4 : foreign ? 3 : (names || variadic) ? 2 : 1) * sizeof(std::uint32_t);
				if (!seen.insert(record.name).second || record.data.size() % width != 0)
					throw std::runtime_error("invalid linked module metadata '" + record.name + "'");
				auto &dest = _metadata[record.name];
				for (int offset = 0; static_cast<std::size_t>(offset) < record.data.size();)
				{
					std::uint32_t index;
					offset += module::read_u32(record.data, offset, index);
					if (variadic)
					{
						std::uint32_t fixed;
						offset += module::read_u32(record.data, offset, fixed);
						module::write_u32(dest, physical_functions(index));
						module::write_u32(dest, fixed);
						continue;
					}
					if (names || locations || slots)
					{
						std::uint32_t name;
						offset += module::read_u32(record.data, offset, name);
						module::write_u32(dest, physical_functions(index));
						module::write_u32(dest, indices.strings(name));
						for (int field = 0; field < (locations ? 3 : slots ? 2 : 0); ++field)
						{
							std::uint32_t value;
							offset += module::read_u32(record.data, offset, value);
							module::write_u32(dest, value);
						}
						continue;
					}
					const auto linked = threaded ? physical_functions(index) : foreign ? indices.functions(index) :
						abstract ? indices.types(index) : indices.members(index);
					module::write_u32(dest, linked);
					if (foreign)
					{
						std::uint32_t library, symbol;
						offset += module::read_u32(record.data, offset, library);
						offset += module::read_u32(record.data, offset, symbol);
						auto path_index = indices.strings(library);
						if (dynamic && path.parent_path() != _root_directory)
							path_index = relocate_library_path(path, input._string.strings[library]);
						module::write_u32(dest, path_index);
						module::write_u32(dest, indices.strings(symbol));
					}
				}
			}
		}

		std::uint32_t relocate_library_path(const fs_path &module_path, const std::string &name)
		{
			if (name.find('\0') != std::string::npos)
				throw std::runtime_error("invalid native library path in linked module");
			const auto path = utf8_path(name);
			if (path.has_root_path() || (path.extension() != ".dll" && path.extension() != ".so" && path.extension() != ".dylib"))
				throw std::runtime_error("invalid native library path in linked module");
			const auto relative = (module_path.parent_path() / path).lexically_normal().lexically_relative(_root_directory);
			if (relative.empty())
				throw std::runtime_error("cannot describe a native library path relative to the executable module");
			const auto index = static_cast<std::uint32_t>(_result->_string.strings.size());
			_result->_string.strings.push_back(generic_utf8(relative));
			return index;
		}

		std::uint32_t append_startup(std::span<const std::uint32_t> initializers, std::uint32_t target)
		{
			const auto index = static_cast<std::uint32_t>(_result->_function.entries.size());
			const auto type = _result->_function.entries[target].type_index;
			_result->_function.entries.push_back({type, static_cast<std::uint32_t>(_result->_code.entries.size())});
			auto &code = _result->_code.entries.emplace_back().code;
			module::write_u32(code, 0);
			for (auto initializer : initializers)
				emit(code, opcode::call_, initializer);
			emit(code, opcode::call_, target);
			module::write_u8(code, static_cast<std::uint8_t>(opcode::ret_));
			return index;
		}

		fs_path _root_directory;
		std::size_t _decoded_size;
		const std::map<fs_path, const module *> *_artifacts;
		std::shared_ptr<module> _result = std::make_shared<module>();
		module_type_pool _type_pool;
		std::map<module_type_ref, std::uint32_t> _canonical_types;
		std::map<fs_path, library> _loaded;
		std::map<fs_path, std::vector<std::byte>> _embedded;
		std::map<std::string, std::vector<std::byte>> _metadata;
		std::vector<std::uint32_t> _initializers;
	};
}

std::shared_ptr<x::module> x::load_module(const std::filesystem::path &path)
{
	return load_module(read_file(path), path);
}

std::shared_ptr<x::module> x::load_module(const std::vector<std::byte> &bytes,
	const std::filesystem::path &origin, std::vector<std::filesystem::path> *dependencies,
	const std::map<std::filesystem::path, const module *> *artifacts)
{
	std::size_t decoded_size;
	auto mod = decode_module(bytes, &decoded_size);
	if (mod->_import.modules.empty())
		return mod;
	const auto root = std::filesystem::absolute(origin).lexically_normal();
	return module_linker(root, decoded_size, artifacts).link(*mod, root, dependencies);
}

std::vector<std::byte> x::reload_module_signature(const module &image, bool ignore_class_layout)
{
	x::module shape;
	shape._version = image._version;
	shape._type = image._type;
	shape._import = image._import;
	shape._function = image._function;
	shape._vtable = image._vtable;
	shape._global = image._global;
	shape._member = image._member;
	shape._export = image._export;
	shape._data = image._data;
	std::map<std::string_view, std::uint32_t> strings;
	const auto normalize_string = [&](std::uint32_t index) -> std::uint32_t {
		if (index == no_module_index)
			return index;
		if (index >= image._string.strings.size())
			throw std::runtime_error("invalid string index in module layout");
		const auto &name = image._string.strings[index];
		const auto [mapped, added] = strings.try_emplace(name, static_cast<std::uint32_t>(shape._string.strings.size()));
		if (added)
			shape._string.strings.push_back(name);
		return mapped->second;
	};
	for (auto &type : shape._type.entries)
		std::visit([&](auto &record) {
			if constexpr (requires { record.name; })
				record.name = normalize_string(record.name);
			if constexpr (std::is_same_v<std::remove_cvref_t<decltype(record)>, module::type_section::class_type>)
			{
				if (ignore_class_layout)
					record.member_indices.clear();
			}
			if constexpr (std::is_same_v<std::remove_cvref_t<decltype(record)>, module::type_section::struct_type>)
			{
				record.owner = normalize_string(record.owner);
				record.symbol = normalize_string(record.symbol);
				for (auto &field : record.fields)
					field.name = normalize_string(field.name);
			}
		}, type.info);
	if (ignore_class_layout)
	{
		shape._member.entries.clear();
		std::erase_if(shape._export.entries, [](const auto &entry) {
			return entry.type == module::export_section::export_t::member_;
		});
	}
	for (auto &member : shape._member.entries)
		member.name = normalize_string(member.name);
	bool keep_raw_strings = !shape._import.modules.empty() || !shape._data.entries.empty();
	for (const auto &section : image._custom.entries)
	{
		const auto &name = section.name;
		if (name == "build_fingerprint" || name == source_locations_section_name ||
			name == debug_names_section_name || name == debug_slots_section_name || (ignore_class_layout && name == public_fields_section_name))
			continue;
		const bool foreign = name == foreign_functions_section_name || name == static_foreign_functions_section_name;
		if (foreign || name == function_names_section_name || name == enum_contracts_section_name ||
			name == object_contracts_section_name)
		{
			module::custom_section::entry normalized{name, {}};
			int offset = 0;
			const auto read = [&] {
				std::uint32_t word;
				offset += module::read_u32(section.data, offset, word);
				return word;
			};
			const auto emit = [&](std::uint32_t word) { module::write_u32(normalized.data, word); };
			while (static_cast<std::size_t>(offset) < section.data.size())
			{
				emit(read());
				emit(normalize_string(read()));
				if (name != function_names_section_name)
					emit(normalize_string(read()));
				if (name == enum_contracts_section_name)
				{
					const auto count = read();
					emit(count);
					for (std::uint32_t i = 0; i < (count & ~hidden_enum_contract); ++i)
					{
						emit(normalize_string(read()));
						emit(read());
					}
				}
				else if (name == object_contracts_section_name)
				{
					emit(read()); // Class flags.
					const auto bases = read();
					emit(bases);
					for (std::uint32_t i = 0; i < bases; ++i)
						emit(read());
					const auto methods = read();
					emit(methods);
					for (std::uint32_t i = 0; i < methods; ++i)
					{
						emit(normalize_string(read()));
						emit(read());
						emit(read());
					}
					const auto fields = read();
					emit(ignore_class_layout ? 0 : fields);
					for (std::uint32_t i = 0; i < fields; ++i)
					{
						const auto member = read();
						const auto access = read();
						if (!ignore_class_layout)
						{
							emit(member);
							emit(access);
						}
					}
				}
			}
			shape._custom.entries.push_back(std::move(normalized));
		}
		else
		{
			shape._custom.entries.push_back(section);
			keep_raw_strings |= name != entry_section_name && name != module_initializer_section_name &&
				name != worker_initializer_section_name && name != abstract_classes_section_name &&
				name != public_fields_section_name && name != foreign_variadic_section_name && name != foreign_threaded_section_name;
		}
	}
	if (keep_raw_strings)
		shape._string.strings.insert(shape._string.strings.end(), image._string.strings.begin(), image._string.strings.end());
	return module::save_to_memory(shape);
}
