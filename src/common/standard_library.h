#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace x
{
	enum class standard_type { void_, bool_, int32_, int64_, float64_, string_, bytes, strings, datagram, signal, any_task,
		http_response, worker_function, worker_result, object_, process_capture, gc_statistics, cptr_ };

	enum class standard_function : std::uint32_t
	{
		print, println, read_line, to_bytes, from_bytes, sqrt, pow, floor, ceil, round, exp, log,
		regex_matches, regex_search, regex_replace,
		fs_read, fs_write, fs_exists, fs_is_file, fs_is_directory, fs_create_directories, fs_remove, fs_size, fs_list,
		path_join, path_parent, path_name, path_extension, path_normalize,
		current_directory, environment_has, environment_get, platform, architecture,
		wall_time, monotonic_time, thread_id, cpu_count, process_id, run_process,
		tcp_listen, tcp_connect, tcp_accept, tcp_port, tcp_timeout, tcp_send, tcp_receive, tcp_close,
		net_resolve, udp_bind, udp_send, udp_receive,
		create_signal, notify_signal,
		tcp_accept_async, tcp_send_async, tcp_receive_async, udp_receive_async,
		cancel_task,
		text_find, text_starts_with, text_ends_with, text_split, text_join, text_trim_ascii,
		http_available, http_request,
		run_parallel,
		parallel_channel_create, parallel_channel_send, parallel_channel_receive, parallel_channel_close,
		parallel_atomic_create, parallel_atomic_load, parallel_atomic_store, parallel_atomic_compare_exchange, parallel_atomic_add,
		set_task_quantum,
		enter_task_critical, leave_task_critical,
		file_open_read, file_open_write, file_read, file_seek, file_write, file_flush, file_close,
		path_absolute, path_canonical, path_is_absolute,
		tcp_shutdown_write, udp_send_async,
		reload_module,
		net_resolve_async, tcp_connect_async,
		fs_read_async, fs_write_async, file_read_async, file_seek_async, file_write_async, file_flush_async, fs_stamp_async,
		capture_process, tls_connect, tls_read, tls_write, tls_close, gc_stats, random_bytes, slice_bytes,
		tls_server_available, tls_listen, tls_accept, tls_server_read, tls_server_write, tls_server_open,
		time_zone_available, time_zone_offset, time_zone_resolve,
		fs_watch_available, fs_watch_open, fs_watch_poll, fs_watch_close,
		process_spawn, process_write, process_stdout, process_stderr, process_wait, process_close_input,
		process_terminate, process_close,
		ffi_callbacks_available, ffi_retain_callback, ffi_release_callback,
		gc_compaction_slices,
		run_shared_vm, shared_vm_instructions,
		copy_bytes, mask_bytes,
		tls_listen_protocols, tls_server_protocol,
		http2_available, http2_open, http2_close, http2_active, http2_feed, http2_drain,
		http2_take_request, http2_take_headers, http2_take_body, http2_respond, http2_response_pending,
	};

	inline constexpr std::size_t max_standard_arguments = 6;
	inline constexpr std::size_t standard_gc_statistic_fields = 10;

	struct standard_signature
	{
		std::string_view name;
		standard_type result;
		std::array<standard_type, max_standard_arguments> parameters;
		bool asynchronous = false;

		bool has_result_type_index() const
		{
			return asynchronous || result == standard_type::bytes || result == standard_type::strings ||
				result == standard_type::datagram || result == standard_type::signal ||
				result == standard_type::http_response || result == standard_type::process_capture ||
				result == standard_type::gc_statistics;
		}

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
		{"netResolve", standard_type::strings, {standard_type::string_}},
		{"udpBind", standard_type::int32_, {standard_type::string_, standard_type::int32_}},
		{"udpSend", standard_type::void_, {standard_type::int32_, standard_type::string_, standard_type::int32_, standard_type::bytes}},
		{"udpReceive", standard_type::datagram, {standard_type::int32_}},
		{"createSignal", standard_type::signal, {}},
		{"notifySignal", standard_type::void_, {standard_type::signal}},
		{"tcpAcceptAsync", standard_type::int32_, {standard_type::int32_}, true},
		{"tcpSendAsync", standard_type::void_, {standard_type::int32_, standard_type::bytes}, true},
		{"tcpReceiveAsync", standard_type::bytes, {standard_type::int32_, standard_type::int32_}, true},
		{"udpReceiveAsync", standard_type::datagram, {standard_type::int32_}, true},
		{"cancelTask", standard_type::bool_, {standard_type::any_task}},
		{"textFind", standard_type::int32_, {standard_type::string_, standard_type::string_}},
		{"textStartsWith", standard_type::bool_, {standard_type::string_, standard_type::string_}},
		{"textEndsWith", standard_type::bool_, {standard_type::string_, standard_type::string_}},
		{"textSplit", standard_type::strings, {standard_type::string_, standard_type::string_}},
		{"textJoin", standard_type::string_, {standard_type::strings, standard_type::string_}},
		{"textTrimAscii", standard_type::string_, {standard_type::string_}},
		{"httpAvailable", standard_type::bool_, {}},
		{"httpRequest", standard_type::http_response, {
			standard_type::string_, standard_type::string_, standard_type::strings, standard_type::bytes,
			standard_type::int32_, standard_type::string_}, true},
		{"runParallel", standard_type::worker_result, {standard_type::worker_function}, true},
		{"parallelChannelCreate", standard_type::object_, {standard_type::int32_}},
		{"parallelChannelSend", standard_type::void_, {standard_type::object_, standard_type::object_}, true},
		{"parallelChannelReceive", standard_type::object_, {standard_type::object_}, true},
		{"parallelChannelClose", standard_type::void_, {standard_type::object_}},
		{"parallelAtomicCreate", standard_type::object_, {standard_type::int64_}},
		{"parallelAtomicLoad", standard_type::int64_, {standard_type::object_}},
		{"parallelAtomicStore", standard_type::void_, {standard_type::object_, standard_type::int64_}},
		{"parallelAtomicCompareExchange", standard_type::bool_, {standard_type::object_, standard_type::int64_, standard_type::int64_}},
		{"parallelAtomicAdd", standard_type::int64_, {standard_type::object_, standard_type::int64_}},
		{"setTaskQuantum", standard_type::void_, {standard_type::int32_}},
		{"enterTaskCritical", standard_type::void_, {}},
		{"leaveTaskCritical", standard_type::void_, {}},
		{"fileOpenRead", standard_type::int32_, {standard_type::string_}},
		{"fileOpenWrite", standard_type::int32_, {standard_type::string_, standard_type::bool_}},
		{"fileRead", standard_type::bytes, {standard_type::int32_, standard_type::int32_}},
		{"fileSeek", standard_type::void_, {standard_type::int32_, standard_type::int64_}},
		{"fileWrite", standard_type::void_, {standard_type::int32_, standard_type::bytes}},
		{"fileFlush", standard_type::void_, {standard_type::int32_}},
		{"fileClose", standard_type::void_, {standard_type::int32_}},
		{"pathAbsolute", standard_type::string_, {standard_type::string_}},
		{"pathCanonical", standard_type::string_, {standard_type::string_}},
		{"pathIsAbsolute", standard_type::bool_, {standard_type::string_}},
		{"tcpShutdownWrite", standard_type::void_, {standard_type::int32_}},
		{"udpSendAsync", standard_type::void_,
			{standard_type::int32_, standard_type::string_, standard_type::int32_, standard_type::bytes}, true},
		{"reloadModule", standard_type::bool_, {standard_type::string_}},
		{"netResolveAsync", standard_type::strings, {standard_type::string_, standard_type::int32_}, true},
		{"tcpConnectAsync", standard_type::int32_,
			{standard_type::string_, standard_type::int32_, standard_type::int32_}, true},
		{"fsReadAsync", standard_type::bytes, {standard_type::string_}, true},
		{"fsWriteAsync", standard_type::void_, {standard_type::string_, standard_type::bytes}, true},
		{"fileReadAsync", standard_type::bytes, {standard_type::int32_, standard_type::int32_}, true},
		{"fileSeekAsync", standard_type::void_, {standard_type::int32_, standard_type::int64_}, true},
		{"fileWriteAsync", standard_type::void_, {standard_type::int32_, standard_type::bytes}, true},
		{"fileFlushAsync", standard_type::void_, {standard_type::int32_}, true},
		{"fsStampAsync", standard_type::string_, {standard_type::string_}, true},
		{"captureProcess", standard_type::process_capture, {standard_type::string_, standard_type::strings, standard_type::bytes}},
		{"tlsConnect", standard_type::int32_,
			{standard_type::string_, standard_type::int32_, standard_type::int32_, standard_type::string_}, true},
		{"tlsRead", standard_type::bytes, {standard_type::int32_, standard_type::int32_, standard_type::int32_}, true},
		{"tlsWrite", standard_type::void_, {standard_type::int32_, standard_type::bytes, standard_type::int32_}, true},
		{"tlsClose", standard_type::void_, {standard_type::int32_}},
		{"gcStats", standard_type::gc_statistics, {}},
		{"randomBytes", standard_type::bytes, {standard_type::int32_}},
		{"sliceBytes", standard_type::bytes, {standard_type::bytes, standard_type::int32_, standard_type::int32_}},
		{"tlsServerAvailable", standard_type::bool_, {}},
		{"tlsListen", standard_type::int32_, {standard_type::string_, standard_type::int32_, standard_type::string_, standard_type::string_}},
		{"tlsAccept", standard_type::int32_, {standard_type::int32_, standard_type::int32_}, true},
		{"tlsServerRead", standard_type::bytes, {standard_type::int32_, standard_type::int32_}, true},
		{"tlsServerWrite", standard_type::void_, {standard_type::int32_, standard_type::bytes}, true},
		{"tlsServerOpen", standard_type::bool_, {standard_type::int32_}},
		{"timeZoneAvailable", standard_type::bool_, {}},
		{"timeZoneOffset", standard_type::int32_, {standard_type::int64_, standard_type::string_}},
		{"timeZoneResolve", standard_type::int64_, {standard_type::int64_, standard_type::string_, standard_type::int32_}},
		{"fsWatchAvailable", standard_type::bool_, {}},
		{"fsWatchOpen", standard_type::int32_, {standard_type::string_}},
		{"fsWatchPoll", standard_type::strings, {standard_type::int32_}},
		{"fsWatchClose", standard_type::void_, {standard_type::int32_}},
		{"processSpawn", standard_type::int32_, {standard_type::string_, standard_type::strings}},
		{"processWrite", standard_type::void_, {standard_type::int32_, standard_type::bytes}, true},
		{"processStdout", standard_type::bytes, {standard_type::int32_, standard_type::int32_}, true},
		{"processStderr", standard_type::bytes, {standard_type::int32_, standard_type::int32_}, true},
		{"processWait", standard_type::int32_, {standard_type::int32_}, true},
		{"processCloseInput", standard_type::void_, {standard_type::int32_}},
		{"processTerminate", standard_type::bool_, {standard_type::int32_}},
		{"processClose", standard_type::void_, {standard_type::int32_}},
		{"ffiCallbacksAvailable", standard_type::bool_, {}},
		{"ffiRetainCallback", standard_type::cptr_, {standard_type::object_, standard_type::bool_}},
		{"ffiReleaseCallback", standard_type::bool_, {standard_type::cptr_}},
		{"gcCompactionSlices", standard_type::int64_, {}},
		{"runSharedVM", standard_type::worker_result, {standard_type::worker_function}, true},
		{"sharedVMInstructions", standard_type::int64_, {}},
		{"copyBytes", standard_type::void_, {standard_type::bytes, standard_type::int32_, standard_type::bytes}},
		{"maskBytes", standard_type::void_, {standard_type::bytes, standard_type::bytes, standard_type::int32_}},
		{"tlsListenProtocols", standard_type::int32_, {standard_type::string_, standard_type::int32_,
			standard_type::string_, standard_type::string_, standard_type::strings}},
		{"tlsServerProtocol", standard_type::string_, {standard_type::int32_}},
		{"http2Available", standard_type::bool_, {}},
		{"http2Open", standard_type::int32_, {}},
		{"http2Close", standard_type::void_, {standard_type::int32_}},
		{"http2Active", standard_type::bool_, {standard_type::int32_}},
		{"http2Feed", standard_type::void_, {standard_type::int32_, standard_type::bytes}},
		{"http2Drain", standard_type::bytes, {standard_type::int32_}},
		{"http2TakeRequest", standard_type::int32_, {standard_type::int32_}},
		{"http2TakeHeaders", standard_type::strings, {standard_type::int32_, standard_type::int32_}},
		{"http2TakeBody", standard_type::bytes, {standard_type::int32_, standard_type::int32_}},
		{"http2Respond", standard_type::void_, {standard_type::int32_, standard_type::int32_,
			standard_type::int32_, standard_type::strings, standard_type::bytes}},
		{"http2ResponsePending", standard_type::bool_, {standard_type::int32_, standard_type::int32_}},
	};

	inline constexpr std::string_view standard_intrinsic_prefix = "std.internal.";
}
