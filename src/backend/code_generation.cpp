#include "code_generation.h"

#include <algorithm>
#include <bit>
#include <stdexcept>
#include <optional>
#include <unordered_map>
#include <unordered_set>

#include "common/bytecode.h"
#include "common/mir_node.h"
#include "common/module.h"
#include "common/module_interface.h"
#include "common/numeric.h"
#include "common/standard_library.h"

namespace
{
	using namespace x;
	using opcode = bytecode_t;
	using instruction = mirnode_t;

	class module_writer
	{
	public:
		module_writer(const mir_module &mir, bool debug_information)
		{
			_module._version = module_version;
			for (const auto &function : mir.functions)
			{
				const auto index = static_cast<std::uint32_t>(_functions.size());
				_functions.emplace(function.get(), index);
			}
			// Class field edits must leave scalar and nominal class indices stable for hot reload.
			for (const auto &[name, type] : mir.types)
				if (type->kind == type_kind_t::base_)
					type_index(*type);
			for (const auto &[name, type] : mir.types)
				if (type->kind == type_kind_t::class_)
					type_index(*type);
			module::custom_section::entry abstract_classes{std::string(abstract_classes_section_name), {}};
			for (const auto &[name, type] : mir.types)
				if (type->kind == type_kind_t::class_)
				{
					write_class_fields(*type);
					if (type->is_abstract && type->imported_object_module.empty())
						module::write_u32(abstract_classes.data, type_index(*type));
				}
			for (const auto &[name, type] : mir.types)
				if (type->kind == type_kind_t::struct_ && (type->struct_exported || !type->imported_struct_module.empty()))
					type_index(*type);
			if (!abstract_classes.data.empty())
				_module._custom.entries.push_back(std::move(abstract_classes));
			if (!_public_fields.empty())
			{
				auto &metadata = _module._custom.entries.emplace_back();
				metadata.name = public_fields_section_name;
				for (auto index : _public_fields)
					module::write_u32(metadata.data, index);
			}
			for (const auto &global : mir.globals)
				_module._global.entries.push_back({global->is_thread, global->is_mutable, type_index(*global->type()), no_module_index});
			for (const auto &function : mir.functions)
				write_signature(*function, _functions.at(function.get()));
			module::custom_section::entry foreign{std::string(foreign_functions_section_name), {}};
			module::custom_section::entry static_foreign{std::string(static_foreign_functions_section_name), {}};
			module::custom_section::entry variadic{std::string(foreign_variadic_section_name), {}};
			module::custom_section::entry threaded{std::string(foreign_threaded_section_name), {}};
			for (const auto &function : mir.functions)
				if (function->is_external)
				{
					auto &data = function->foreign_static ? static_foreign.data : foreign.data;
					module::write_u32(data, _functions.at(function.get()));
					module::write_u32(data, string_index(function->foreign_library));
					module::write_u32(data, string_index(function->foreign_symbol));
					if (function->foreign_threaded)
						module::write_u32(threaded.data, _functions.at(function.get()));
					if (function->foreign_fixed_arguments)
					{
						module::write_u32(variadic.data, _functions.at(function.get()));
						module::write_u32(variadic.data, function->foreign_fixed_arguments);
					}
				}
			if (!foreign.data.empty())
				_module._custom.entries.push_back(std::move(foreign));
			if (!static_foreign.data.empty())
				_module._custom.entries.push_back(std::move(static_foreign));
			if (!variadic.data.empty())
				_module._custom.entries.push_back(std::move(variadic));
			if (!threaded.data.empty())
				_module._custom.entries.push_back(std::move(threaded));

			auto &entry = _module._custom.entries.emplace_back();
			entry.name = mir.entry ? entry_section_name : module_initializer_section_name;
			module::write_u32(entry.data, _functions.at(mir.entry ? mir.entry : mir.initializer));
			if (mir.entry && mir.initializer)
			{
				auto &initializer = _module._custom.entries.emplace_back();
				initializer.name = worker_initializer_section_name;
				module::write_u32(initializer.data, _functions.at(mir.initializer));
			}
			write_enum_contracts(mir);
			write_object_contracts(mir);
			write_exports(mir);
			write_function_names(mir);
			if (debug_information)
				write_debug_names(mir);

			module::custom_section::entry locations{std::string(source_locations_section_name), {}};
			for (const auto &function : mir.functions)
				write_function(*function, debug_information ? &locations.data : nullptr);
			if (!locations.data.empty())
				_module._custom.entries.push_back(std::move(locations));
			write_imports(mir);
		}

		x::module result() { return std::move(_module); }

	private:
		void write_function_names(const mir_module &mir)
		{
			module::custom_section::entry section{std::string(function_names_section_name), {}};
			for (const auto &function : mir.functions)
				if (!function->name().empty())
				{
					module::write_u32(section.data, _functions.at(function.get()));
					module::write_u32(section.data, string_index(function->name()));
				}
			if (!section.data.empty())
				_module._custom.entries.push_back(std::move(section));
		}

		void write_debug_names(const mir_module &mir)
		{
			module::custom_section::entry functions{std::string(debug_names_section_name), {}};
			module::custom_section::entry variables{std::string(debug_slots_section_name), {}};
			for (const auto &function : mir.functions)
			{
				if (function->debug_name.empty() || function->is_external || function->is_abstract || function->is_imported_member)
					continue;
				const auto index = _functions.at(function.get());
				module::write_u32(functions.data, index);
				module::write_u32(functions.data, string_index(function->debug_name));
				const auto write_slots = [&](const auto &slots, std::uint32_t kind) {
					for (const auto &slot : slots)
						if (!slot->name.empty())
							for (auto word : {index, string_index(slot->name), kind, slot->index})
								module::write_u32(variables.data, word);
				};
				write_slots(function->parameters, 0);
				write_slots(function->locals, 1);
			}
			if (!functions.data.empty())
				_module._custom.entries.push_back(std::move(functions));
			if (!variables.data.empty())
				_module._custom.entries.push_back(std::move(variables));
		}

		void write_object_contracts(const mir_module &mir)
		{
			module::custom_section::entry section{std::string(object_contracts_section_name), {}};
			for (const auto &[name, type] : mir.types)
			{
				const auto is_class = type->kind == type_kind_t::class_;
				if ((!is_class && type->kind != type_kind_t::interface_) || (mir.entry && type->imported_object_module.empty()))
					continue;
				const auto index = type_index(*type);
				module::write_u32(section.data, index);
				module::write_u32(section.data, type->imported_object_module.empty() ? no_module_index
					: string_index(type->imported_object_module));
				module::write_u32(section.data, string_index(type->object_symbol));
				const auto flags = (type->object_exported ? public_object_contract : 0) |
					(type->is_final ? final_object_contract : 0) | (type->is_abstract ? abstract_object_contract : 0);
				module::write_u32(section.data, flags);
				const auto *layout = std::get_if<module::type_section::class_type>(&_module._type.entries[index].info);
				if (layout)
				{
					const auto has_base = layout->base_index != no_module_index;
					module::write_u32(section.data, static_cast<std::uint32_t>(layout->interface_indices.size() + has_base));
					if (has_base)
						module::write_u32(section.data, layout->base_index);
					for (auto contract : layout->interface_indices)
						module::write_u32(section.data, contract);
				}
				else
				{
					module::write_u32(section.data, static_cast<std::uint32_t>(type->interface_bases.size()));
					for (const auto &base : type->interface_bases)
						module::write_u32(section.data, type_index(*base));
				}
				const auto &methods = is_class ? type->class_methods : type->interface_methods;
				module::write_u32(section.data, static_cast<std::uint32_t>(methods.size()));
				for (const auto *method : methods)
				{
					module::write_u32(section.data, string_index(method->name()));
					module::write_u32(section.data, _functions.at(method));
					const auto member_flags = static_cast<std::uint32_t>(method->qualifiers) |
						(static_cast<std::uint32_t>(method->access) << method_access_shift) |
						(method->is_constructor ? method_constructor : 0);
					module::write_u32(section.data, member_flags);
				}
				if (layout)
				{
					const auto inherited = type->base_class ? type->base_class->fields.size() : 0;
					module::write_u32(section.data, static_cast<std::uint32_t>(type->fields.size() - inherited));
					for (auto offset = inherited; offset < type->fields.size(); ++offset)
					{
						module::write_u32(section.data, layout->member_indices.at(offset));
						module::write_u32(section.data, static_cast<std::uint32_t>(type->fields[offset].access));
					}
				}
			}
			if (!section.data.empty())
				_module._custom.entries.push_back(std::move(section));
		}

		void write_enum_contracts(const mir_module &mir)
		{
			module::custom_section::entry contracts{std::string(enum_contracts_section_name), {}};
			for (const auto &[name, type] : mir.types)
				if (type->kind == type_kind_t::enum_)
				{
					module::write_u32(contracts.data, type_index(*type));
					module::write_u32(contracts.data, type->imported_enum_module.empty() ? no_module_index
						: string_index(type->imported_enum_module));
					module::write_u32(contracts.data, string_index(type->enum_symbol));
					module::write_u32(contracts.data, static_cast<std::uint32_t>(type->enum_members.size()) |
						(type->enum_exported ? 0 : hidden_enum_contract));
					for (const auto &[member, value] : type->enum_members)
					{
						module::write_u32(contracts.data, string_index(member));
						module::write_i32(contracts.data, value);
					}
				}
			if (!contracts.data.empty())
				_module._custom.entries.push_back(std::move(contracts));
		}

		void write_exports(const mir_module &mir)
		{
			if (mir.function_exports.empty() && mir.global_exports.empty() && mir.type_alias_exports.empty())
				return;
			std::vector<std::pair<std::string, std::uint32_t>> alias_types;
			for (const auto &[name, target] : mir.type_alias_exports)
				alias_types.emplace_back(name, target->is_void() ? no_module_index : type_index(*target));
			module_type_pool types;
			module_interface_reader reader(_module, types);
			module::custom_section::entry functions{std::string(function_exports_section_name), {}};
			module::custom_section::entry globals{std::string(global_exports_section_name), {}};
			module::custom_section::entry aliases{std::string(type_alias_exports_section_name), {}};
			for (const auto &[name, function] : mir.function_exports)
			{
				const auto index = _functions.at(function);
				if (reader.function_signature(index))
				{
					module::write_u32(functions.data, string_index(name));
					module::write_u32(functions.data, index);
					module::write_u8(functions.data, function->is_async);
				}
			}
			for (const auto &[name, index] : mir.global_exports)
				if (reader.global_signature(index))
				{
					module::write_u32(globals.data, string_index(name));
					module::write_u32(globals.data, index);
				}
			for (const auto &[name, index] : alias_types)
				if (index == no_module_index || reader.type(index))
				{
					module::write_u32(aliases.data, string_index(name));
					module::write_u32(aliases.data, index);
				}
			if (!functions.data.empty())
				_module._custom.entries.push_back(std::move(functions));
			if (!globals.data.empty())
				_module._custom.entries.push_back(std::move(globals));
			if (!aliases.data.empty())
				_module._custom.entries.push_back(std::move(aliases));
		}

		std::uint32_t call_target(const mir_function *function)
		{
			if (!function->imported_module.empty())
				_used_imports.insert(function);
			return _functions.at(function);
		}

		std::uint32_t global_index(const mir_operand &operand)
		{
			const auto &global = static_cast<const mir_global_operand &>(operand);
			if (!global.imported_module.empty())
				_used_global_imports.insert(global.index);
			return global.index;
		}

		void write_imports(const mir_module &mir)
		{
			using kind = module::import_section::import_t;
			std::unordered_map<std::string, std::size_t> libraries;
			const auto dependency = [&](const std::string &path) -> module::import_section::module & {
				const auto [library, added] = libraries.try_emplace(path, _module._import.modules.size());
				if (added)
					_module._import.modules.push_back({module_version, string_index(path), {}});
				return _module._import.modules[library->second];
			};
			for (const auto &path : mir.module_imports)
				dependency(path);
			for (const auto &function : mir.functions)
				if (_used_imports.contains(function.get()))
				{
					auto &library = dependency(function->imported_module);
					library.entries.push_back({function->is_async ? kind::async_function_ : kind::function_,
						string_index(function->imported_symbol), _functions.at(function.get())});
				}
			for (const auto &global : mir.globals)
				if (_used_global_imports.contains(global->index))
				{
					auto &library = dependency(global->imported_module);
					library.entries.push_back({kind::global_, string_index(global->imported_symbol), global->index});
				}
			for (const auto &[name, type] : mir.types)
				if (!type->imported_enum_module.empty())
				{
					auto &library = dependency(type->imported_enum_module);
					library.entries.push_back({kind::type_, string_index(type->enum_symbol), type_index(*type)});
				}
			for (const auto &[name, type] : mir.types)
				if (!type->imported_struct_module.empty())
				{
					auto &library = dependency(type->imported_struct_module);
					library.entries.push_back({kind::type_, string_index(type->struct_symbol), type_index(*type)});
				}
			for (const auto &[name, type] : mir.types)
				if (!type->imported_object_module.empty())
				{
					auto &library = dependency(type->imported_object_module);
					library.entries.push_back({kind::type_, string_index(type->object_symbol), type_index(*type)});
				}
		}

		std::uint32_t string_index(const std::string &text)
		{
			auto [entry, inserted] = _strings.try_emplace(text, static_cast<std::uint32_t>(_strings.size()));
			if (inserted)
				_module._string.strings.push_back(text);
			return entry->second;
		}

		std::uint32_t type_index(const mir_type &type)
		{
			if (const auto existing = _types.find(type.name); existing != _types.end())
				return existing->second;

			using types = module::type_section;
			const auto index = static_cast<std::uint32_t>(_module._type.entries.size());
			_types.emplace(type.name, index);
			_module._type.entries.emplace_back();
			types::entry item;
			if (type.kind == type_kind_t::array_)
				item = {types::type_t::array_, types::array_type{type_index(*type.element_type), 1}};
			else if (type.kind == type_kind_t::tuple_)
			{
				types::tuple_type tuple;
				for (const auto &element : type.element_types)
					tuple.element_types.push_back(type_index(*element));
				item = {types::type_t::tuple_, std::move(tuple)};
			}
			else if (type.kind == type_kind_t::struct_)
			{
				types::struct_type record{
					string_index(type.display_name),
					type.imported_struct_module.empty() ? no_module_index : string_index(type.imported_struct_module),
					string_index(type.struct_symbol),
					type.struct_exported,
				};
				for (const auto &field : type.fields)
				{
					record.element_types.push_back(type_index(*field.type.lock()));
					record.fields.push_back({string_index(field.name), field.is_mutable});
				}
				item = {types::type_t::struct_, std::move(record)};
			}
			else if (type.kind == type_kind_t::function_)
				item = {types::type_t::function_, signature_type(type.param_types, *type.return_type)};
			else if (type.kind == type_kind_t::task_)
				item = {types::type_t::task_, types::task_type{
					type.return_type->is_void() ? no_module_index : type_index(*type.return_type)}};
			else if (type.kind == type_kind_t::generator_)
				item = {types::type_t::generator_, types::generator_type{type_index(*type.return_type)}};
			else if (type.kind == type_kind_t::enum_)
				item = {types::type_t::enum_, types::enum_type{string_index(type.display_name), type.enum_values}};
			else if (type.kind == type_kind_t::interface_)
			{
				types::interface_type contract{string_index(type.display_name), {}};
				for (const auto *method : type.interface_methods)
					contract.function_indices.push_back(_functions.at(method));
				item = {types::type_t::interface_, std::move(contract)};
			}
			else if (type.kind == type_kind_t::class_)
			{
				const auto base = type.base_class ? type_index(*type.base_class) : no_module_index;
				types::class_type object{no_module_index, string_index(type.display_name), base, {}, {}, {}};
				if (!type.virtual_methods.empty() || !type.interface_bindings.empty())
				{
					module::vtable_section::entry table{index, {}};
					for (const auto *method : type.virtual_methods)
						table.function_indices.push_back(_functions.at(method));
					for (const auto &binding : type.interface_bindings)
					{
						object.interface_indices.push_back(type_index(*binding.type));
						for (const auto *method : binding.methods)
							table.function_indices.push_back(_functions.at(method));
					}
					object.vtable = static_cast<std::uint32_t>(_module._vtable.entries.size());
					_module._vtable.entries.push_back(std::move(table));
				}
				item = {types::type_t::class_, std::move(object)};
			}
			else
				item = {types::type_t::base_, types::base_type{string_index(type.name)}};
			_module._type.entries[index] = std::move(item);
			return index;
		}

		void write_class_fields(const mir_type &type)
		{
			if (!_class_layouts.insert(&type).second)
				return;
			const auto index = type_index(type);
			std::vector<std::uint32_t> fields;
			if (type.base_class)
			{
				write_class_fields(*type.base_class);
				const auto base = type_index(*type.base_class);
				fields = std::get<module::type_section::class_type>(_module._type.entries[base].info).member_indices;
			}
			for (auto offset = static_cast<std::uint32_t>(fields.size()); offset < type.fields.size(); ++offset)
			{
				const auto &field = type.fields[offset];
				const auto field_type = type_index(*field.type.lock());
				const auto field_index = static_cast<std::uint32_t>(_module._member.entries.size());
				fields.push_back(field_index);
				_module._member.entries.push_back({false, field.is_mutable, string_index(field.name), field_type, offset});
				if (field.access == access_modifier_t::public_ && type.imported_object_module.empty())
					_public_fields.push_back(field_index);
			}
			std::get<module::type_section::class_type>(_module._type.entries[index].info).member_indices = std::move(fields);
		}

		module::type_section::function_type signature_type(const std::vector<std::shared_ptr<mir_type>> &parameters,
			const mir_type &result)
		{
			module::type_section::function_type signature;
			for (const auto &parameter : parameters)
				signature.params.push_back(type_index(*parameter));
			if (!result.is_void())
				signature.results.push_back(type_index(result));
			return signature;
		}

		void write_signature(const mir_function &function, std::uint32_t code_index)
		{
			std::vector<std::shared_ptr<mir_type>> parameters;
			for (const auto &parameter : function.parameters)
				parameters.push_back(parameter->type());
			auto signature = signature_type(parameters, *function.return_type);
			const auto signature_index = static_cast<std::uint32_t>(_module._type.entries.size());
			_module._type.entries.push_back({module::type_section::type_t::function_, std::move(signature)});
			_module._function.entries.push_back({signature_index, code_index});
		}

		class function_writer
		{
		public:
			function_writer(module_writer &owner, const mir_function &function, std::vector<std::byte> &code,
				std::vector<std::byte> *locations)
				: _owner(owner), _code(code), _slot_count(static_cast<std::uint32_t>(function.locals.size()))
			{
				module::write_u32(_code, 0);
				const auto path = locations && !function.source_path.empty() ? _owner.string_index(function.source_path) : no_module_index;
				const auto index = _owner._functions.at(&function);
				for (const auto &block : function.blocks)
				{
					if (!block->terminator())
						throw std::logic_error("MIR block has no terminator");
					_offsets.emplace(block.get(), static_cast<std::uint32_t>(_code.size()));
					std::optional<std::pair<std::size_t, std::size_t>> previous;
					for (const auto &inst : block->instructions)
					{
						const auto offset = _code.size();
						emit(*inst);
						const auto location = std::pair{inst->line(), inst->column()};
						if (path == no_module_index || _code.size() == offset || previous == location)
							continue;
						previous = location;
						for (const auto word : {index, path, static_cast<std::uint32_t>(offset),
							static_cast<std::uint32_t>(location.first), static_cast<std::uint32_t>(location.second)})
							module::write_u32(*locations, word);
					}
				}
				patch_u32(0, _slot_count);
				for (const auto &branch : _branches)
					patch_u32(branch.offset, _offsets.at(branch.target));
			}

		private:
			void patch_u32(std::size_t offset, std::uint32_t value)
			{
				for (unsigned shift = 0; shift < 32; shift += 8)
					_code[offset++] = static_cast<std::byte>((value >> shift) & 0xff);
			}

			void write(opcode op)
			{
				static_assert(static_cast<unsigned>(opcode::write_text_task_) < 256);
				module::write_u8(_code, static_cast<std::uint8_t>(op));
			}

			void write(opcode op, std::uint32_t argument)
			{
				write(op);
				module::write_u32(_code, argument);
			}

			void jump(opcode op, const mir_operand &label)
			{
				write(op);
				_branches.push_back({_code.size(), static_cast<const mir_label_operand &>(label).block});
				module::write_u32(_code, 0);
			}

			std::uint32_t temporary_slot(const mir_operand &operand)
			{
				const auto id = static_cast<const mir_temp_operand &>(operand).id;
				auto [entry, inserted] = _temporaries.try_emplace(id, _slot_count);
				if (inserted)
					++_slot_count;
				return entry->second;
			}

			void load(const mir_operand &operand)
			{
				switch (operand.kind())
				{
				case instruction::operand_local:
					write(opcode::ldloc_, static_cast<const mir_local_operand &>(operand).index);
					return;
				case instruction::operand_param:
					write(opcode::ldarg_, static_cast<const mir_param_operand &>(operand).index);
					return;
				case instruction::operand_global:
					write(opcode::ldglobal_, _owner.global_index(operand));
					return;
				case instruction::operand_temp:
					write(opcode::ldloc_, temporary_slot(operand));
					return;
				case instruction::operand_const:
				{
					const auto &constant = static_cast<const mir_const_operand &>(operand).value;
					const auto type = operand.type();
					if (std::holds_alternative<std::monostate>(constant))
						write(opcode::ldc_null_);
					else if (const auto *boolean = std::get_if<bool>(&constant))
						write(*boolean ? opcode::ldc_true_ : opcode::ldc_false_);
					else if (const auto *floating = std::get_if<double>(&constant))
					{
						write(opcode::ldc_floating_, static_cast<std::uint32_t>(type->base_type));
						module::write_u64(_code, std::bit_cast<std::uint64_t>(*floating));
					}
					else if (type->is_integer() && type->base_type != basetype_t::int32_)
					{
						const auto *number = std::get_if<std::uint64_t>(&constant);
						write(opcode::ldc_wide_integer_, static_cast<std::uint32_t>(type->base_type));
						module::write_u64(_code, number ? *number : static_cast<std::uint64_t>(std::get<std::int64_t>(constant)));
					}
					else if (const auto *integer = std::get_if<std::int64_t>(&constant))
					{
						write(opcode::ldc_i32_);
						module::write_i32(_code, static_cast<std::int32_t>(*integer));
						if (type->kind == type_kind_t::enum_)
							write(opcode::cast_, _owner.type_index(*type));
					}
					else
						write(opcode::ldc_str_, _owner.string_index(std::get<std::string>(constant)));
					return;
				}
				default: throw std::logic_error("unsupported MIR operand in bytecode generation");
				}
			}

			void store(const mir_operand &operand)
			{
				switch (operand.kind())
				{
				case instruction::operand_local:
					write(opcode::stloc_, static_cast<const mir_local_operand &>(operand).index);
					return;
				case instruction::operand_param:
					write(opcode::starg_, static_cast<const mir_param_operand &>(operand).index);
					return;
				case instruction::operand_global:
					write(opcode::stglobal_, _owner.global_index(operand));
					return;
				case instruction::operand_temp:
					write(opcode::stloc_, temporary_slot(operand));
					return;
				default: throw std::logic_error("invalid MIR store destination");
				}
			}

			void emit_call(const mir_instruction &inst)
			{
				if (inst.opcode() == instruction::inst_callvirt)
				{
					load(*inst.operands[0]);
					const auto &callee = static_cast<const mir_function_operand &>(*inst.operands[1]);
					for (std::size_t i = 2; i < inst.operands.size(); ++i)
						load(*inst.operands[i]);
					const auto receiver_kind = callee.function->parameters.front()->type()->kind;
					write(receiver_kind == type_kind_t::interface_ ? opcode::callinterface_ : opcode::callvirt_,
						_owner._functions.at(callee.function));
					return;
				}
				const auto &callee = static_cast<const mir_function_operand &>(*inst.operands[0]);
				for (std::size_t i = 1; i < inst.operands.size(); ++i)
					load(*inst.operands[i]);
				if (inst.opcode() == instruction::inst_call)
					write(opcode::call_, _owner.call_target(callee.function));
				else if (callee.fullname == println_name)
					write(opcode::callnative_, static_cast<std::uint32_t>(builtin_function::println));
				else if (callee.fullname == sleep_name)
					write(opcode::sleep_task_, _owner.type_index(*inst.result_type));
				else if (callee.fullname == read_text_name)
					write(opcode::read_text_task_, _owner.type_index(*inst.result_type));
				else if (callee.fullname == write_text_name)
					write(opcode::write_text_task_, _owner.type_index(*inst.result_type));
				else if (callee.fullname.starts_with(standard_intrinsic_prefix))
				{
					const auto name = std::string_view(callee.fullname).substr(standard_intrinsic_prefix.size());
					const auto builtin = std::ranges::find(standard_functions, name, &standard_signature::name);
					if (builtin == std::end(standard_functions))
						throw std::logic_error("unknown standard library intrinsic");
					write(opcode::call_std_, static_cast<std::uint32_t>(builtin - std::begin(standard_functions)));
					module::write_u32(_code, builtin->has_result_type_index() ? _owner.type_index(*inst.result_type) : no_module_index);
				}
				else
					throw std::logic_error("unknown native function in MIR");
			}

			static opcode stack_opcode(const mir_instruction &inst)
			{
				switch (inst.opcode())
				{
				case instruction::inst_add:
					return inst.result_type->base_type == basetype_t::string_ ? opcode::concat_str_ : opcode::add_i32_;
				case instruction::inst_sub: return opcode::sub_i32_;
				case instruction::inst_mul: return opcode::mul_i32_;
				case instruction::inst_div: return opcode::div_i32_;
				case instruction::inst_mod: return opcode::mod_i32_;
				case instruction::inst_neg: return opcode::neg_i32_;
				case instruction::inst_and: return opcode::and_;
				case instruction::inst_or: return opcode::or_;
				case instruction::inst_xor: return opcode::xor_;
				case instruction::inst_not: return opcode::not_;
				case instruction::inst_shl: return opcode::shl_;
				case instruction::inst_shr: return opcode::shr_;
				case instruction::inst_eq: return opcode::eq_;
				case instruction::inst_ne: return opcode::ne_;
				case instruction::inst_lt: return opcode::lt_;
				case instruction::inst_le: return opcode::le_;
				case instruction::inst_gt: return opcode::gt_;
				case instruction::inst_ge: return opcode::ge_;
				case instruction::inst_arrlen: return opcode::arrlen_;
				case instruction::inst_ldelem: return opcode::ldelem_;
				case instruction::inst_stelem: return opcode::stelem_;
				default: throw std::logic_error("unsupported MIR operation in bytecode generation");
				}
			}

			static std::optional<numeric_operation> numeric_operation_for(instruction op)
			{
				switch (op)
				{
				case instruction::inst_add: return numeric_operation::add;
				case instruction::inst_sub: return numeric_operation::subtract;
				case instruction::inst_mul: return numeric_operation::multiply;
				case instruction::inst_div: return numeric_operation::divide;
				case instruction::inst_mod: return numeric_operation::remainder;
				case instruction::inst_and: return numeric_operation::and_bits;
				case instruction::inst_or: return numeric_operation::or_bits;
				case instruction::inst_xor: return numeric_operation::xor_bits;
				case instruction::inst_shl: return numeric_operation::shift_left;
				case instruction::inst_shr: return numeric_operation::shift_right;
				case instruction::inst_lt: return numeric_operation::less;
				case instruction::inst_le: return numeric_operation::less_equal;
				case instruction::inst_gt: return numeric_operation::greater;
				case instruction::inst_ge: return numeric_operation::greater_equal;
				case instruction::inst_neg: return numeric_operation::negate;
				case instruction::inst_not: return numeric_operation::complement;
				default: return {};
				}
			}

			void emit(const mir_instruction &inst)
			{
				const auto &args = inst.operands;
				switch (inst.opcode())
				{
				case instruction::inst_ret:
					if (!args.empty())
						load(*args[0]);
					write(opcode::ret_);
					return;
				case instruction::inst_jmp:
					jump(opcode::jmp_, *args[0]);
					return;
				case instruction::inst_jz:
					load(*args[0]);
					jump(opcode::jz_, *args[2]);
					jump(opcode::jmp_, *args[1]);
					return;
				case instruction::inst_store:
					load(*args[1]);
					store(*args[0]);
					return;
				case instruction::inst_load:
					load(*args[0]);
					break;
				case instruction::inst_call: case instruction::inst_callnative: case instruction::inst_callvirt:
					emit_call(inst);
					break;
				case instruction::inst_newarr:
					load(*args[0]);
					write(opcode::newarr_, _owner.type_index(*inst.result_type));
					break;
				case instruction::inst_newobj:
					write(opcode::newobj_, _owner.type_index(*inst.result_type));
					break;
				case instruction::inst_ldfield: case instruction::inst_stfield:
				{
					const auto class_index = _owner.type_index(*args[0]->type());
					const auto &type = std::get<module::type_section::class_type>(_owner._module._type.entries[class_index].info);
					const auto offset = std::get<std::int64_t>(static_cast<const mir_const_operand &>(*args[1]).value);
					const auto field = type.member_indices.at(static_cast<std::size_t>(offset));
					load(*args[0]);
					if (inst.opcode() == instruction::inst_ldfield)
						write(opcode::ldfield_, field);
					else
					{
						load(*args[2]);
						write(opcode::stfield_, field);
					}
					break;
				}
				case instruction::inst_cast:
					load(*args[0]);
					write(opcode::cast_, _owner.type_index(*inst.type_operand));
					break;
				case instruction::inst_type_test:
					load(*args[0]);
					write(opcode::isinst_, _owner.type_index(*inst.type_operand));
					break;
				case instruction::inst_trycast:
					load(*args[0]);
					write(opcode::trycast_, _owner.type_index(*inst.type_operand));
					break;
				case instruction::inst_dynamic_cast: case instruction::inst_dynamic_is: case instruction::inst_dynamic_as:
				{
					load(*args[0]);
					auto op = opcode::dynamic_cast_;
					if (inst.opcode() == instruction::inst_dynamic_is)
						op = opcode::dynamic_is_;
					else if (inst.opcode() == instruction::inst_dynamic_as)
						op = opcode::dynamic_as_;
					write(op, _owner.type_index(*inst.type_operand));
					break;
				}
				case instruction::inst_typeof:
					load(*args[0]);
					write(opcode::typeof_);
					break;
				case instruction::inst_stringify:
					load(*args[0]);
					write(opcode::stringify_);
					break;
				case instruction::inst_ld_dynamic_field: case instruction::inst_st_dynamic_field:
				{
					load(*args[0]);
					const auto &name = std::get<std::string>(static_cast<const mir_const_operand &>(*args[1]).value);
					if (inst.opcode() == instruction::inst_ld_dynamic_field)
						write(opcode::ld_dynamic_field_, _owner.string_index(name));
					else
					{
						load(*args[2]);
						write(opcode::st_dynamic_field_, _owner.string_index(name));
					}
					break;
				}
				case instruction::inst_enter_catch:
					jump(opcode::enter_catch_, *args[0]);
					return;
				case instruction::inst_enter_cleanup:
					jump(opcode::enter_cleanup_, *args[0]);
					return;
				case instruction::inst_call_cleanup:
					jump(opcode::call_cleanup_, *args[0]);
					return;
				case instruction::inst_leave_handler:
					write(opcode::leave_handler_);
					return;
				case instruction::inst_ret_cleanup:
					write(opcode::ret_cleanup_);
					return;
				case instruction::inst_throw:
					load(*args[0]);
					write(opcode::throw_);
					return;
				case instruction::inst_caught_exception:
					// Unwinding puts the thrown value on the handler's operand stack.
					break;
				case instruction::inst_exception_matches:
					load(*args[0]);
					write(opcode::exception_matches_, _owner.type_index(*inst.type_operand));
					break;
				case instruction::inst_newtuple:
					for (const auto &element : args)
						load(*element);
					write(opcode::newtuple_, _owner.type_index(*inst.result_type));
					break;
				case instruction::inst_ldtuple:
					load(*args[0]);
					write(opcode::ldtuple_, static_cast<std::uint32_t>(
						std::get<std::int64_t>(static_cast<const mir_const_operand &>(*args[1]).value)));
					break;
				case instruction::inst_newclosure:
				{
					const auto &target = static_cast<const mir_function_operand &>(*args[0]);
					for (std::size_t i = 1; i < args.size(); ++i)
						load(*args[i]);
					write(opcode::newclosure_, _owner.call_target(target.function));
					module::write_u32(_code, _owner.type_index(*inst.result_type));
					break;
				}
				case instruction::inst_spawn_task: case instruction::inst_spawn_method: case instruction::inst_new_generator:
				{
					const auto &target = static_cast<const mir_function_operand &>(*args[0]);
					for (std::size_t i = 1; i < args.size(); ++i)
						load(*args[i]);
					auto operation = opcode::spawn_task_;
					if (inst.opcode() == instruction::inst_spawn_method)
						operation = opcode::spawn_method_;
					else if (inst.opcode() == instruction::inst_new_generator)
						operation = target.function->is_async ? opcode::new_async_generator_ : opcode::new_generator_;
					write(operation, _owner.call_target(target.function));
					module::write_u32(_code, _owner.type_index(*inst.result_type));
					break;
				}
				case instruction::inst_await_task:
					load(*args[0]);
					write(opcode::await_typed_task_, _owner.type_index(*args[0]->type()));
					break;
				case instruction::inst_yield_task:
					write(opcode::yield_task_);
					break;
				case instruction::inst_yield_generator:
					load(*args[0]);
					jump(opcode::yield_generator_, *args[1]);
					break;
				case instruction::inst_next_generator:
					load(*args[0]);
					write(opcode::next_generator_);
					break;
				case instruction::inst_generator_current:
					load(*args[0]);
					write(opcode::generator_current_);
					break;
				case instruction::inst_close_generator:
					load(*args[0]);
					write(opcode::close_generator_);
					break;
				case instruction::inst_call_indirect:
					for (const auto &arg : args)
						load(*arg);
					write(opcode::call_indirect_, _owner.type_index(*args[0]->type()));
					break;
				case instruction::inst_conv:
					load(*args[0]);
					if (args[0]->type()->kind == type_kind_t::enum_)
						write(opcode::conv_i32_);
					else
						write(inst.result_type->is_floating() ? opcode::convert_floating_ : opcode::convert_integer_,
							static_cast<std::uint32_t>(inst.result_type->base_type));
					break;
				default:
					for (const auto &arg : args)
						load(*arg);
					if (const auto op = numeric_operation_for(inst.opcode()))
					{
						const auto type = args[0]->type();
						if (type->is_floating())
						{
							if (*op == numeric_operation::negate)
								write(opcode::floating_negate_);
							else
								write(opcode::floating_binary_, static_cast<std::uint32_t>(*op));
							break;
						}
						if (type->is_integer() && type->base_type != basetype_t::int32_)
						{
							write(args.size() == 1 ? opcode::wide_integer_unary_ : opcode::wide_integer_binary_,
								static_cast<std::uint32_t>(*op));
							break;
						}
					}
					write(stack_opcode(inst));
					break;
				}
				if (inst.result)
					store(*inst.result);
			}

			struct branch
			{
				std::size_t offset;
				const mir_basic_block *target;
			};

			module_writer &_owner;
			std::vector<std::byte> &_code;
			std::uint32_t _slot_count;
			std::unordered_map<std::uint32_t, std::uint32_t> _temporaries;
			std::unordered_map<const mir_basic_block *, std::uint32_t> _offsets;
			std::vector<branch> _branches;
		};

		void write_function(const mir_function &function, std::vector<std::byte> *locations)
		{
			auto &code = _module._code.entries.emplace_back().code;
			if (function.is_abstract || function.is_external || function.is_imported_member || !function.imported_module.empty())
			{
				module::write_u32(code, 0);
				module::write_u8(code, static_cast<std::uint8_t>(opcode::halt_));
			}
			else
				function_writer(*this, function, code, locations);
		}

		x::module _module;
		std::unordered_map<std::string, std::uint32_t> _strings;
		std::unordered_map<std::string, std::uint32_t> _types;
		std::unordered_map<const mir_function *, std::uint32_t> _functions;
		std::unordered_set<const mir_function *> _used_imports;
		std::unordered_set<std::uint32_t> _used_global_imports;
		std::unordered_set<const mir_type *> _class_layouts;
		std::vector<std::uint32_t> _public_fields;
	};
}

x::module x::generate_bytecode(const mir_module &mir, bool debug_information)
{
	return module_writer(mir, debug_information).result();
}
