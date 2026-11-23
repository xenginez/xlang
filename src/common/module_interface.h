#pragma once

#include <filesystem>
#include <optional>
#include <set>
#include <span>
#include <string_view>

#include "module.h"

namespace x
{
	enum class module_type_kind { primitive, array, tuple, function, task };
	struct module_type;
	using module_type_ref = std::shared_ptr<const module_type>;

	// Child types are interned before their parent. Comparing child handles tests
	// structural identity without traversing a potentially shared type graph.
	struct module_type
	{
		module_type_kind kind;
		basetype_t primitive = basetype_t::void_;
		std::vector<module_type_ref> children; // Function and task result comes first, null for void.
		std::size_t depth = 0;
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

	struct module_library_interface
	{
		std::uint32_t initializer;
		std::vector<module_function_export> functions;
		std::vector<module_global_export> globals;
		std::vector<module_type_alias_export> type_aliases;
	};

	std::optional<std::uint32_t> module_function_record(const module &mod, std::string_view name);
	std::filesystem::path relative_module_path(std::string_view name);

	class module_interface_reader
	{
	public:
		module_interface_reader(const module &mod, module_type_pool &pool);
		module_type_ref type(std::uint32_t index);
		std::optional<module_signature> function_signature(std::uint32_t index);
		std::optional<module_global_signature> global_signature(std::uint32_t index);
		module_library_interface exports();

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

		const module &_module;
		module_type_pool &_pool;
		std::vector<cache_entry> _cache;
	};
}
