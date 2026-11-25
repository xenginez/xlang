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

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <vector>
#include <variant>

namespace x
{
	class module : public std::enable_shared_from_this<module>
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
				task_,
				struct_,
				generator_,
			};
			struct base_type
			{
				std::uint32_t name; // string section index
			};
			struct enum_type
			{
				std::uint32_t name; // string section index
				std::vector<std::int32_t> values; // sorted, distinct underlying values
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
			struct task_type
			{
				std::uint32_t result;
			};
			struct generator_type
			{
				std::uint32_t element;
			};
			struct struct_type
			{
				struct field
				{
					std::uint32_t name;
					bool is_mutable;
				};
				std::uint32_t name;
				std::uint32_t owner;
				std::uint32_t symbol;
				bool is_public;
				std::vector<std::uint32_t> element_types;
				std::vector<field> fields;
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
					namespace_type,
					task_type,
					struct_type,
					generator_type>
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
				async_function_,
			};
			struct entry
			{
				import_t type;
				std::uint32_t name;		 // string section index
				std::uint32_t index = 0; // type_section|vtable_section|global_section|function_section 索引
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
		struct vtable_section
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
				bool is_thread = false;
				bool is_mutable = false;
				std::uint32_t type_index; // type_section 索引
				std::uint32_t data_index; // data_section 索引
			};

			std::vector<entry> entries;
		};
		struct member_section
		{
			struct entry
			{
				bool is_thread = false;
				bool is_mutable = false;
				std::uint32_t name;		  // string section index
				std::uint32_t type_index; // type_section 索引
				std::uint32_t offset = 0;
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

		static constexpr std::size_t max_file_size = 16 * 1024 * 1024;

	public:
		std::int32_t _version = 0;
		type_section _type;
		import_section _import;
		function_section _function;
		vtable_section _vtable;
		global_section _global;
		member_section _member;
		export_section _export;
		code_section _code;
		data_section _data;
		string_section _string;
		custom_section _custom;

	public:
		static std::vector<std::byte> save_to_memory(const module &mod);
		static std::shared_ptr<module> load_from_memory(const std::vector<std::byte> &data, std::size_t *decoded_size = nullptr);

	public:
		static int write_i8(std::vector<std::byte> &bytes, std::int8_t value);
		static int write_u8(std::vector<std::byte> &bytes, std::uint8_t value);
		static int write_i16(std::vector<std::byte> &bytes, std::int16_t value);
		static int write_u16(std::vector<std::byte> &bytes, std::uint16_t value);
		static int write_i32(std::vector<std::byte> &bytes, std::int32_t value);
		static int write_u32(std::vector<std::byte> &bytes, std::uint32_t value);
		static int write_i64(std::vector<std::byte> &bytes, std::int64_t value);
		static int write_u64(std::vector<std::byte> &bytes, std::uint64_t value);
		static int write_f32(std::vector<std::byte> &bytes, float value);
		static int write_f64(std::vector<std::byte> &bytes, double value);
		static int write_str(std::vector<std::byte> &bytes, const std::string &value);

	public:
		static int read_i8(const std::vector<std::byte> &bytes, int offset, std::int8_t &value);
		static int read_u8(const std::vector<std::byte> &bytes, int offset, std::uint8_t &value);
		static int read_i16(const std::vector<std::byte> &bytes, int offset, std::int16_t &value);
		static int read_u16(const std::vector<std::byte> &bytes, int offset, std::uint16_t &value);
		static int read_i32(const std::vector<std::byte> &bytes, int offset, std::int32_t &value);
		static int read_u32(const std::vector<std::byte> &bytes, int offset, std::uint32_t &value);
		static int read_i64(const std::vector<std::byte> &bytes, int offset, std::int64_t &value);
		static int read_u64(const std::vector<std::byte> &bytes, int offset, std::uint64_t &value);
		static int read_f32(const std::vector<std::byte> &bytes, int offset, float &value);
		static int read_f64(const std::vector<std::byte> &bytes, int offset, double &value);
		static int read_str(const std::vector<std::byte> &bytes, int offset, std::string &value);
	};

	const module::type_section::class_type &class_type(const module &mod, std::uint32_t index);
	const module::type_section::interface_type &interface_type(const module &mod, std::uint32_t index);
	bool class_is_a(const module &mod, std::uint32_t actual, std::uint32_t expected);
	std::span<const std::uint32_t> class_table(const module &mod, std::uint32_t index);
	std::span<const std::uint32_t> virtual_table(const module &mod, std::uint32_t index);
}
