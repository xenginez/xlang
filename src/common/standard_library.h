#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace x
{
	enum class standard_type { void_, bool_, int32_, int64_, float64_, string_, bytes, strings };

	enum class standard_function : std::uint32_t
	{
		print, println, read_line, to_bytes, from_bytes, sqrt, pow, floor, ceil, round, exp, log,
		regex_matches, regex_search, regex_replace,
		fs_read, fs_write, fs_exists, fs_is_file, fs_is_directory, fs_create_directories, fs_remove, fs_size, fs_list,
		path_join, path_parent, path_name, path_extension, path_normalize,
		current_directory, environment_has, environment_get, platform, architecture,
		wall_time, monotonic_time, thread_id, cpu_count, process_id, run_process,
		tcp_listen, tcp_connect, tcp_accept, tcp_port, tcp_timeout, tcp_send, tcp_receive, tcp_close,
	};

	struct standard_signature
	{
		std::string_view name;
		standard_type result;
		std::array<standard_type, 3> parameters;

		std::span<const standard_type> arguments() const
		{
			std::size_t count = 0;
			while (count < parameters.size() && parameters[count] != standard_type::void_)
				++count;
			return std::span(parameters).first(count);
		}
	};

	// Keep the ordering stable because modules encode these indices.
	inline constexpr standard_signature standard_functions[] = {
		{"print", standard_type::void_, {standard_type::string_}},
		{"println", standard_type::void_, {standard_type::string_}},
		{"readLine", standard_type::string_, {}},
		{"toBytes", standard_type::bytes, {standard_type::string_}},
		{"fromBytes", standard_type::string_, {standard_type::bytes}},
		{"sqrt", standard_type::float64_, {standard_type::float64_}},
		{"pow", standard_type::float64_, {standard_type::float64_, standard_type::float64_}},
		{"floor", standard_type::float64_, {standard_type::float64_}},
		{"ceil", standard_type::float64_, {standard_type::float64_}},
		{"round", standard_type::float64_, {standard_type::float64_}},
		{"exp", standard_type::float64_, {standard_type::float64_}},
		{"log", standard_type::float64_, {standard_type::float64_}},
		{"regexMatches", standard_type::bool_, {standard_type::string_, standard_type::string_}},
		{"regexSearch", standard_type::int32_, {standard_type::string_, standard_type::string_}},
		{"regexReplace", standard_type::string_, {standard_type::string_, standard_type::string_, standard_type::string_}},
		{"fsRead", standard_type::bytes, {standard_type::string_}},
		{"fsWrite", standard_type::void_, {standard_type::string_, standard_type::bytes}},
		{"fsExists", standard_type::bool_, {standard_type::string_}},
		{"fsIsFile", standard_type::bool_, {standard_type::string_}},
		{"fsIsDirectory", standard_type::bool_, {standard_type::string_}},
		{"fsCreateDirectories", standard_type::bool_, {standard_type::string_}},
		{"fsRemove", standard_type::bool_, {standard_type::string_}},
		{"fsSize", standard_type::int64_, {standard_type::string_}},
		{"fsList", standard_type::strings, {standard_type::string_}},
		{"pathJoin", standard_type::string_, {standard_type::string_, standard_type::string_}},
		{"pathParent", standard_type::string_, {standard_type::string_}},
		{"pathName", standard_type::string_, {standard_type::string_}},
		{"pathExtension", standard_type::string_, {standard_type::string_}},
		{"pathNormalize", standard_type::string_, {standard_type::string_}},
		{"currentDirectory", standard_type::string_, {}},
		{"environmentHas", standard_type::bool_, {standard_type::string_}},
		{"environmentGet", standard_type::string_, {standard_type::string_}},
		{"platform", standard_type::string_, {}},
		{"architecture", standard_type::string_, {}},
		{"wallTime", standard_type::int64_, {}},
		{"monotonicTime", standard_type::int64_, {}},
		{"threadId", standard_type::int64_, {}},
		{"cpuCount", standard_type::int32_, {}},
		{"processId", standard_type::int64_, {}},
		{"runProcess", standard_type::int32_, {standard_type::string_, standard_type::strings}},
		{"tcpListen", standard_type::int32_, {standard_type::string_, standard_type::int32_}},
		{"tcpConnect", standard_type::int32_, {standard_type::string_, standard_type::int32_, standard_type::int32_}},
		{"tcpAccept", standard_type::int32_, {standard_type::int32_}},
		{"tcpPort", standard_type::int32_, {standard_type::int32_}},
		{"tcpTimeout", standard_type::void_, {standard_type::int32_, standard_type::int32_}},
		{"tcpSend", standard_type::void_, {standard_type::int32_, standard_type::bytes}},
		{"tcpReceive", standard_type::bytes, {standard_type::int32_, standard_type::int32_}},
		{"tcpClose", standard_type::void_, {standard_type::int32_}},
	};

	inline constexpr std::string_view standard_intrinsic_prefix = "std.internal.";
}
