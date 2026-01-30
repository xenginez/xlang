/*!
 * \file	module.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/26
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include "global.h"

#include <memory>
#include <string>
#include <vector>
#include <variant>

namespace x
{
	class module
	{
	public:
		struct type_section
		{
			enum class type_t
			{
				base_,
				enum_,
				using_,
				class_,
				array_,
				tuple_,
				function_,
				interface_,
				namespace_,
			};
			struct base_type
			{
				std::uint32_t name; // string section index
			};
			struct enum_type
			{
				std::uint32_t name;			  // string section index
				std::vector<uint32_t> values; // global section indices
			};
			struct using_type
			{
				std::uint32_t name;	 // string section index
				uint32_t type_index; // type section index
			};
			struct class_type
			{
				uint32_t vtable;						 // table section index
				std::uint32_t name;						 // string section index
				uint32_t base_index;					 // type section index
				std::vector<uint32_t> interface_indices; // type section indices
				std::vector<uint32_t> global_indices;	 // global section indices
				std::vector<uint32_t> member_indices;	 // member section indices
			};
			struct array_type
			{
				uint32_t type_index; // type section index
				std::uint32_t dimensions = 1;
			};
			struct tuple_type
			{
				std::vector<uint32_t> element_types; // type section indices
			};
			struct function_type
			{
				std::vector<uint32_t> params;  // type section indices
				std::vector<uint32_t> results; // type section indices
			};
			struct interface_type
			{
				std::uint32_t name;						// string section index
				std::vector<uint32_t> function_indices; // function section indices
			};
			struct namespace_type
			{
				std::uint32_t name; // string section index
			};

			struct entry
			{
				type_t type;
				std::variant<
					std::monostate,
					base_type,
					enum_type,
					using_type,
					class_type,
					array_type,
					tuple_type,
					function_type,
					interface_type,
					namespace_type>
					info;
			};

			std::vector<entry> entries;
		};
		struct import_section
		{
			enum class import_t
			{
				type_,
				table_,
				global_,
				function_,
			};
			struct entry
			{
				import_t type;
				std::uint32_t name;		 // string section index
				std::uint32_t index = 0; // type_section|table_section|global_section|function_section 索引
			};
			struct module
			{
				int version;
				std::uint32_t name; // string section index
				std::vector<entry> entries;
			};

			std::vector<module> modules;
		};
		struct function_section
		{
			struct entry
			{
				std::uint32_t type_index; // type_section 索引
				std::uint32_t code_index; // code_section 索引
			};

			std::vector<entry> entries;
		};
		struct table_section
		{
			struct entry
			{
				std::uint32_t type_index;					 // type_section 索引
				std::vector<std::uint32_t> function_indices; // function_section 索引
			};

			std::vector<entry> entries;
		};
		struct global_section
		{
			struct entry
			{
				std::uint32_t type_index; // type_section 索引
				bool is_mutable = false;
				std::uint32_t data_index; // data_section 索引
			};

			std::vector<entry> entries;
		};
		struct member_section
		{
			struct entry
			{
				std::uint32_t name;		  // string section index
				std::uint32_t type_index; // type_section 索引
				std::uint32_t offset = 0;
				bool is_mutable = false;
			};

			std::vector<entry> entries;
		};
		struct export_section
		{
			enum class export_t
			{
				type_,
				global_,
				member_,
				function_,
			};

			struct entry
			{
				export_t type;
				std::uint32_t index; // 索引
				access_modifier_t modifier;
			};

			std::vector<entry> entries;
		};
		struct code_section
		{
			struct entry
			{
				std::vector<std::byte> code;
			};
			std::vector<entry> entries;
		};
		struct data_section
		{
			struct entry
			{
				std::vector<std::byte> data;
			};
			std::vector<entry> entries;
		};
		struct string_section
		{
			std::vector<std::string> strings;
		};
		struct custom_section
		{
			struct entry
			{
				std::string name;
				std::vector<std::byte> data;
			};
			std::vector<entry> entries;
		};

	public:
		module() = default;
		~module() = default;

	public:
		int version;
		type_section type;
		import_section import;
		function_section function;
		table_section table;
		global_section global;
		member_section member;
		export_section export;
		code_section code;
		data_section data;
		string_section string;
		custom_section custom;

	public:
		static std::vector<std::byte> save_to_memory(const module &mod);
		static std::shared_ptr<module> load_from_memory(const std::vector<std::byte> &data);
	};
}
