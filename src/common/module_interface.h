#pragma once

#include "embedded_library.h"

#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string_view>
#include <tuple>

#include "module.h"

namespace x
{
	enum class module_type_kind { primitive, array, tuple, function, task, enumeration, interface_, class_, structure, generator };
	struct module_type;
	using module_type_ref = std::shared_ptr<const module_type>;

	struct module_nominal_type
	{
		std::filesystem::path owner;
		std::filesystem::path file;
		std::string symbol;
		auto operator<=>(const module_nominal_type &other) const
		{
			return std::tie(owner, symbol) <=> std::tie(other.owner, other.symbol);
		}
		bool operator==(const module_nominal_type &other) const { return (*this <=> other) == 0; }
	};

	struct module_enum_type
	{
		std::filesystem::path owner;
		std::filesystem::path file;
		std::string name;
		std::map<std::string, std::int32_t> members;
		std::string symbol;
		bool is_public;
		auto operator<=>(const module_enum_type &other) const
		{
			return std::tie(owner, symbol, name, members, is_public) <=>
				std::tie(other.owner, other.symbol, other.name, other.members, other.is_public);
		}
		bool operator==(const module_enum_type &other) const { return (*this <=> other) == 0; }
	};

	struct module_struct_type
	{
		std::string name;
		bool is_public;
		std::vector<std::pair<std::string, bool>> fields;
		auto operator<=>(const module_struct_type &) const = default;
	};

	// Child types are interned before their parent. Comparing child handles tests
	// structural identity without traversing a potentially shared type graph.
	struct module_type
	{
		module_type_kind kind;
		basetype_t primitive = basetype_t::void_;
		std::vector<module_type_ref> children; // Function and task result comes first, null for void.
		std::size_t depth = 0;
		std::optional<module_enum_type> enumeration;
		std::optional<module_nominal_type> nominal;
		std::optional<module_struct_type> structure;
		auto operator<=>(const module_type &) const = default;
	};

	class module_type_pool
	{
	public:
		module_type_ref intern(module_type type);

	private:
		struct compare_types
		{
			bool operator()(const module_type_ref &left, const module_type_ref &right) const { return *left < *right; }
		};
		std::set<module_type_ref, compare_types> _types;
	};

	struct module_signature
	{
		std::vector<module_type_ref> parameters;
		module_type_ref result; // Null represents a void result.
		auto operator<=>(const module_signature &) const = default;
	};

	struct module_function_export
	{
		std::string name;
		module_signature signature;
		std::uint32_t index;
		bool is_async;
	};

	struct module_global_signature
	{
		module_type_ref type;
		bool is_mutable;
		bool is_thread;
		bool operator==(const module_global_signature &) const = default;
	};

	struct module_global_export
	{
		std::string name;
		module_global_signature signature;
		std::uint32_t index;
	};

	struct module_type_alias_export
	{
		std::string name;
		module_type_ref target;
	};

	struct module_enum_export
	{
		std::uint32_t index;
		module_type_ref type;
	};

	inline constexpr std::uint32_t public_object_contract = 1;
	inline constexpr std::uint32_t final_object_contract = 2;
	inline constexpr std::uint32_t abstract_object_contract = 4;
	inline constexpr std::uint32_t hidden_enum_contract = 1u << 31;
	inline constexpr unsigned method_access_shift = 8;
	inline constexpr std::uint32_t method_constructor = 1u << 10;
	inline constexpr auto method_qualifiers = qualified_t::static_ | qualified_t::abstract_ | qualified_t::virtual_ |
		qualified_t::override_ | qualified_t::final_ | qualified_t::async_;

	struct module_method_contract
	{
		std::string name;
		module_signature signature;
		std::uint32_t index;
		std::uint32_t flags;
		access_modifier_t access() const { return static_cast<access_modifier_t>((flags >> method_access_shift) & 3); }
		qualified_t qualifiers() const { return static_cast<qualified_t>(flags & static_cast<std::uint32_t>(method_qualifiers)); }
		bool is_constructor() const { return (flags & method_constructor) != 0; }
		bool same_layout(const module_method_contract &other) const;
	};

	struct module_field_contract
	{
		std::string name;
		module_type_ref type;
		std::uint32_t index;
		access_modifier_t access;
		bool is_mutable;
		bool same_layout(const module_field_contract &other) const;
	};

	struct module_object_contract
	{
		module_type_ref type;
		std::string name;
		std::uint32_t index;
		std::uint32_t flags;
		bool imported;
		std::vector<module_type_ref> bases;
		std::vector<module_method_contract> methods;
		std::vector<module_field_contract> fields;
		bool same_layout(const module_object_contract &other) const;
	};

	struct module_library_interface
	{
		std::uint32_t initializer;
		std::vector<module_function_export> functions;
		std::vector<module_global_export> globals;
		std::vector<module_type_alias_export> type_aliases;
		std::vector<module_enum_export> enums;
		std::vector<module_object_contract> objects;
		std::vector<std::pair<std::uint32_t, module_type_ref>> structs;
	};

	std::optional<std::uint32_t> module_function_record(const module &mod, std::string_view name);
	std::vector<std::string_view> module_function_names(const module &mod);
	std::filesystem::path relative_module_path(std::string_view name);

	class module_interface_reader
	{
	public:
		module_interface_reader(const module &mod, module_type_pool &pool, const std::filesystem::path &file = {});
		module_type_ref type(std::uint32_t index);
		bool is_imported_enum(std::uint32_t index) const;
		bool is_imported_object(std::uint32_t index) const;
		bool is_imported_struct(std::uint32_t index) const;
		module_object_contract object_contract(std::uint32_t index);
		std::optional<module_signature> function_signature(std::uint32_t index);
		std::optional<module_global_signature> global_signature(std::uint32_t index);
		module_library_interface exports();
		std::filesystem::path dependency_path(std::string_view name) const;
		bool has_embedded_path(std::string_view name) const { return _embedded_paths.contains(name); }

	private:
		enum class state { unread, visiting, complete };
		struct cache_entry
		{
			state status = state::unread;
			module_type_ref type;
		};
		module_type_ref read_type(std::uint32_t index, std::size_t depth);
		module_type_ref read_children(module_type_kind kind, std::span<const std::uint32_t> children,
			std::size_t depth, std::optional<std::uint32_t> result_index = {});
		std::vector<module_function_export> read_functions(std::uint32_t initializer);
		std::vector<module_global_export> read_globals();
		std::vector<module_type_alias_export> read_type_aliases();
		void read_enum_contracts(const std::filesystem::path &file);
		void read_object_contracts(const std::filesystem::path &file);
		struct enum_contract
		{
			module_type_ref type;
			bool imported;
		};
		struct object_record
		{
			struct method
			{
				std::string name;
				std::uint32_t index;
				std::uint32_t flags;
			};
			module_type_ref type;
			std::string name;
			std::uint32_t flags;
			bool imported;
			std::vector<std::uint32_t> bases;
			std::vector<method> methods;
			std::vector<std::pair<std::uint32_t, access_modifier_t>> fields;
		};

		const module &_module;
		module_type_pool &_pool;
		std::filesystem::path _file;
		embedded_import_paths _embedded_paths;
		std::vector<cache_entry> _cache;
		std::map<std::uint32_t, enum_contract> _enums;
		std::map<std::uint32_t, object_record> _objects;
	};
}
