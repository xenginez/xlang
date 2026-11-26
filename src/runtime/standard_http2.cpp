#include "standard_http2.h"

#include <stdexcept>

#ifdef XLANG_ENABLE_HTTP2
#include <algorithm>
#include <charconv>
#include <cstring>
#include <deque>
#include <limits>
#include <map>
#include <string_view>
#include <utility>

#define NGHTTP2_NO_SSIZE_T
#include <nghttp2/nghttp2.h>
#endif

namespace
{
#ifdef XLANG_ENABLE_HTTP2
	constexpr std::size_t max_body = 1024 * 1024;
	constexpr std::size_t max_headers = 64 * 1024;
	constexpr std::size_t max_fields = 256;
	constexpr std::uint32_t max_streams = 16;

	void check(std::int64_t result)
	{
		if (result < 0)
			throw std::runtime_error(std::string("HTTP/2 session error: ") + nghttp2_strerror(static_cast<int>(result)));
	}

	struct request_stream
	{
		std::vector<std::string> headers;
		std::vector<std::byte> body;
		std::string method;
		std::size_t header_bytes = 0;
		std::vector<std::byte> response;
		std::size_t sent = 0;
		bool rejected = false;
		bool delivered = false;
		bool responding = false;
	};

	class connection
	{
	public:
		connection()
		{
			nghttp2_session_callbacks *callbacks = nullptr;
			check(nghttp2_session_callbacks_new(&callbacks));
			const std::unique_ptr<nghttp2_session_callbacks, decltype(&nghttp2_session_callbacks_del)>
				owner(callbacks, nghttp2_session_callbacks_del);
			nghttp2_session_callbacks_set_on_begin_headers_callback(callbacks, begin_headers);
			nghttp2_session_callbacks_set_on_header_callback2(callbacks, header);
			nghttp2_session_callbacks_set_on_data_chunk_recv_callback(callbacks, data);
			nghttp2_session_callbacks_set_on_frame_recv_callback(callbacks, frame_received);
			nghttp2_session_callbacks_set_on_stream_close_callback(callbacks, stream_closed);
			nghttp2_session *session = nullptr;
			check(nghttp2_session_server_new(&session, callbacks, this));
			_session.reset(session);
			const nghttp2_settings_entry settings[] = {
				{NGHTTP2_SETTINGS_MAX_CONCURRENT_STREAMS, max_streams},
				{NGHTTP2_SETTINGS_MAX_HEADER_LIST_SIZE, static_cast<std::uint32_t>(max_headers)}};
			check(nghttp2_submit_settings(session, NGHTTP2_FLAG_NONE, settings, std::size(settings)));
		}

		nghttp2_session *session() const { return _session.get(); }

		request_stream &request(std::int32_t id)
		{
			const auto found = _streams.find(id);
			if (found == _streams.end() || !found->second.delivered)
				throw std::runtime_error("HTTP/2 request stream is closed or invalid");
			return found->second;
		}

		std::int32_t take_request()
		{
			if (_ready.empty())
				return 0;
			const auto id = _ready.front();
			_ready.pop_front();
			_streams.at(id).delivered = true;
			return id;
		}

		bool response_pending(std::int32_t id) const
		{
			const auto found = _streams.find(id);
			return found != _streams.end() && found->second.responding;
		}

	private:
		static int begin_headers(nghttp2_session *session, const nghttp2_frame *frame, void *user) noexcept
		{
			if (frame->hd.type != NGHTTP2_HEADERS || frame->headers.cat != NGHTTP2_HCAT_REQUEST)
				return 0;
			auto &self = *static_cast<connection *>(user);
			try
			{
				if (self._streams.size() < max_streams)
				{
					self._streams.try_emplace(frame->hd.stream_id);
					return 0;
				}
				return nghttp2_submit_rst_stream(session, NGHTTP2_FLAG_NONE, frame->hd.stream_id,
					NGHTTP2_REFUSED_STREAM) == 0 ? NGHTTP2_ERR_TEMPORAL_CALLBACK_FAILURE : NGHTTP2_ERR_CALLBACK_FAILURE;
			}
			catch (...) { return NGHTTP2_ERR_CALLBACK_FAILURE; }
		}

		static int header(nghttp2_session *session, const nghttp2_frame *frame, nghttp2_rcbuf *name,
			nghttp2_rcbuf *value, std::uint8_t, void *user) noexcept
		{
			if (frame->headers.cat != NGHTTP2_HCAT_REQUEST)
				return 0;
			auto &streams = static_cast<connection *>(user)->_streams;
			const auto found = streams.find(frame->hd.stream_id);
			if (found == streams.end() || found->second.rejected)
				return 0;
			auto &request = found->second;
			const auto key = nghttp2_rcbuf_get_buf(name);
			const auto text = nghttp2_rcbuf_get_buf(value);
			constexpr std::size_t field_overhead = 32;
			const auto available = max_headers - request.header_bytes;
			if (request.headers.size() >= max_fields * 2 || available < field_overhead ||
				key.len > available - field_overhead || text.len > available - field_overhead - key.len)
			{
				request.rejected = true;
				return nghttp2_submit_rst_stream(session, NGHTTP2_FLAG_NONE, frame->hd.stream_id,
					NGHTTP2_ENHANCE_YOUR_CALM) == 0 ? NGHTTP2_ERR_TEMPORAL_CALLBACK_FAILURE : NGHTTP2_ERR_CALLBACK_FAILURE;
			}
			try
			{
				request.header_bytes += field_overhead + key.len + text.len;
				request.headers.emplace_back(reinterpret_cast<const char *>(key.base), key.len);
				request.headers.emplace_back(reinterpret_cast<const char *>(text.base), text.len);
				if (request.headers[request.headers.size() - 2] == ":method")
					request.method = request.headers.back();
				return 0;
			}
			catch (...) { return NGHTTP2_ERR_CALLBACK_FAILURE; }
		}

		static int data(nghttp2_session *session, std::uint8_t, std::int32_t id,
			const std::uint8_t *bytes, std::size_t size, void *user) noexcept
		{
			auto &streams = static_cast<connection *>(user)->_streams;
			const auto found = streams.find(id);
			if (found == streams.end() || found->second.rejected || size == 0)
				return 0;
			auto &request = found->second;
			if (size > max_body - request.body.size())
			{
				request.rejected = true;
				return nghttp2_submit_rst_stream(session, NGHTTP2_FLAG_NONE, id,
					NGHTTP2_ENHANCE_YOUR_CALM) == 0 ? 0 : NGHTTP2_ERR_CALLBACK_FAILURE;
			}
			try
			{
				const auto *first = reinterpret_cast<const std::byte *>(bytes);
				request.body.insert(request.body.end(), first, first + size);
				return 0;
			}
			catch (...) { return NGHTTP2_ERR_CALLBACK_FAILURE; }
		}

		static int frame_received(nghttp2_session *, const nghttp2_frame *frame, void *user) noexcept
		{
			if ((frame->hd.type != NGHTTP2_HEADERS && frame->hd.type != NGHTTP2_DATA) ||
				(frame->hd.flags & NGHTTP2_FLAG_END_STREAM) == 0)
				return 0;
			auto &self = *static_cast<connection *>(user);
			const auto found = self._streams.find(frame->hd.stream_id);
			if (found != self._streams.end() && !found->second.rejected)
				try { self._ready.push_back(frame->hd.stream_id); }
				catch (...) { return NGHTTP2_ERR_CALLBACK_FAILURE; }
			return 0;
		}

		static int stream_closed(nghttp2_session *, std::int32_t id, std::uint32_t, void *user) noexcept
		{
			auto &self = *static_cast<connection *>(user);
			self._streams.erase(id);
			std::erase(self._ready, id);
			return 0;
		}

		std::map<std::int32_t, request_stream> _streams;
		std::deque<std::int32_t> _ready;
		std::unique_ptr<nghttp2_session, decltype(&nghttp2_session_del)> _session{nullptr, nghttp2_session_del};
	};

	nghttp2_nv field(std::string &key, std::string &value)
	{
		return {reinterpret_cast<std::uint8_t *>(key.data()), reinterpret_cast<std::uint8_t *>(value.data()),
			key.size(), value.size(), NGHTTP2_NV_FLAG_NONE};
	}
#endif

	[[maybe_unused, noreturn]] void unavailable()
	{
		throw std::runtime_error("HTTP/2 server support is disabled");
	}
}

struct x::http2_sessions::state
{
#ifdef XLANG_ENABLE_HTTP2
	std::map<std::int32_t, connection> sessions;
	std::int32_t next_handle = 1;

	connection &get(std::int32_t handle)
	{
		const auto found = sessions.find(handle);
		if (found == sessions.end())
			throw std::runtime_error("HTTP/2 session is closed or invalid");
		return found->second;
	}
#endif
};

x::http2_sessions::http2_sessions() = default;
x::http2_sessions::~http2_sessions() = default;

x::http2_sessions::state &x::http2_sessions::table()
{
	if (!_state)
		throw std::runtime_error("HTTP/2 session is closed or invalid");
	return *_state;
}

bool x::http2_sessions::available()
{
#ifdef XLANG_ENABLE_HTTP2
	return true;
#else
	return false;
#endif
}

std::int32_t x::http2_sessions::open()
{
#ifdef XLANG_ENABLE_HTTP2
	if (!_state)
		_state = std::make_unique<state>();
	if (_state->sessions.size() >= 32 || _state->next_handle == std::numeric_limits<std::int32_t>::max())
		throw std::runtime_error("HTTP/2 session limit exceeded");
	const auto handle = _state->next_handle++;
	_state->sessions.try_emplace(handle);
	return handle;
#else
	unavailable();
#endif
}

void x::http2_sessions::close(std::int32_t handle)
{
#ifdef XLANG_ENABLE_HTTP2
	if (_state)
		_state->sessions.erase(handle);
#endif
}

bool x::http2_sessions::active(std::int32_t handle)
{
#ifdef XLANG_ENABLE_HTTP2
	const auto session = table().get(handle).session();
	return nghttp2_session_want_read(session) || nghttp2_session_want_write(session);
#else
	unavailable();
#endif
}

void x::http2_sessions::feed(std::int32_t handle, std::span<const std::byte> data)
{
#ifdef XLANG_ENABLE_HTTP2
	const auto count = nghttp2_session_mem_recv2(table().get(handle).session(),
		reinterpret_cast<const std::uint8_t *>(data.data()), data.size());
	check(count);
	if (static_cast<std::size_t>(count) != data.size())
		throw std::runtime_error("HTTP/2 session left input unprocessed");
#else
	unavailable();
#endif
}

std::vector<std::byte> x::http2_sessions::drain(std::int32_t handle)
{
#ifdef XLANG_ENABLE_HTTP2
	const std::uint8_t *data = nullptr;
	const auto count = nghttp2_session_mem_send2(table().get(handle).session(), &data);
	check(count);
	if (count == 0)
		return {};
	const auto first = reinterpret_cast<const std::byte *>(data);
	return {first, first + count};
#else
	unavailable();
#endif
}

std::int32_t x::http2_sessions::take_request(std::int32_t handle)
{
#ifdef XLANG_ENABLE_HTTP2
	return table().get(handle).take_request();
#else
	unavailable();
#endif
}

std::vector<std::string> x::http2_sessions::take_headers(std::int32_t handle, std::int32_t stream)
{
#ifdef XLANG_ENABLE_HTTP2
	return std::move(table().get(handle).request(stream).headers);
#else
	unavailable();
#endif
}

std::vector<std::byte> x::http2_sessions::take_body(std::int32_t handle, std::int32_t stream)
{
#ifdef XLANG_ENABLE_HTTP2
	return std::move(table().get(handle).request(stream).body);
#else
	unavailable();
#endif
}

void x::http2_sessions::respond(std::int32_t handle, std::int32_t stream, std::int32_t status,
	std::vector<std::string> headers, std::vector<std::byte> body)
{
#ifdef XLANG_ENABLE_HTTP2
	auto &conn = table().get(handle);
	auto &request = conn.request(stream);
	if (request.responding)
		throw std::runtime_error("HTTP/2 response was already submitted");
	if (status < 200 || status > 599 || (request.method == "CONNECT" && status < 300))
		throw std::runtime_error("invalid HTTP/2 response status");
	if (body.size() > max_body || (!body.empty() && (request.method == "HEAD" || status == 204 ||
		status == 205 || status == 304)))
		throw std::runtime_error("invalid HTTP/2 response body");
	if (headers.size() % 2 || headers.size() > max_fields * 2)
		throw std::runtime_error("invalid HTTP/2 response headers");
	std::string status_key = ":status";
	auto status_value = std::to_string(status);
	std::vector<nghttp2_nv> fields{field(status_key, status_value)};
	std::size_t bytes = 0;
	bool length_seen = false;
	for (std::size_t i = 0; i < headers.size(); i += 2)
	{
		auto &key = headers[i];
		auto &value = headers[i + 1];
		for (auto &ch : key)
			if (ch >= 'A' && ch <= 'Z')
				ch = static_cast<char>(ch + ('a' - 'A'));
		if (key.empty() || key.front() == ':' || key == "connection" || key == "upgrade" || key == "keep-alive" ||
			key == "proxy-connection" || key == "transfer-encoding" || key == "te" ||
			!nghttp2_check_header_name(reinterpret_cast<const std::uint8_t *>(key.data()), key.size()) ||
			!nghttp2_check_header_value_rfc9113(reinterpret_cast<const std::uint8_t *>(value.data()), value.size()))
			throw std::runtime_error("invalid HTTP/2 response header");
		if (key == "content-length")
		{
			std::uint64_t length = 0;
			const auto parsed = std::from_chars(value.data(), value.data() + value.size(), length);
			if (length_seen || status == 204 || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
				(request.method != "HEAD" && status != 304 && length != body.size()))
				throw std::runtime_error("invalid HTTP/2 response content-length");
			length_seen = true;
		}
		bytes += key.size() + value.size() + 32;
		if (bytes > max_headers)
			throw std::runtime_error("HTTP/2 response headers exceed 64 KiB");
		fields.push_back(field(key, value));
	}
	nghttp2_data_provider2 provider{};
	provider.source.ptr = &request;
	provider.read_callback = [](nghttp2_session *, std::int32_t, std::uint8_t *out, std::size_t maximum,
		std::uint32_t *flags, nghttp2_data_source *source, void *) -> nghttp2_ssize {
		auto &stream = *static_cast<request_stream *>(source->ptr);
		const auto count = std::min(maximum, stream.response.size() - stream.sent);
		if (count != 0)
			std::memcpy(out, stream.response.data() + stream.sent, count);
		stream.sent += count;
		if (stream.sent == stream.response.size())
			*flags |= NGHTTP2_DATA_FLAG_EOF;
		return static_cast<nghttp2_ssize>(count);
	};
	check(nghttp2_submit_response2(conn.session(), stream, fields.data(), fields.size(), body.empty() ? nullptr : &provider));
	request.response = std::move(body);
	request.responding = true;
#else
	unavailable();
#endif
}

bool x::http2_sessions::response_pending(std::int32_t handle, std::int32_t stream)
{
#ifdef XLANG_ENABLE_HTTP2
	return table().get(handle).response_pending(stream);
#else
	unavailable();
#endif
}
