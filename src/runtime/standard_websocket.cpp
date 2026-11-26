#include "standard_websocket.h"

#include <array>
#include <limits>
#include <stdexcept>
#include <utility>

#define ZLIB_CONST
#include <zlib.h>

namespace
{
	constexpr std::array<Bytef, 4> flush_tail{0, 0, 255, 255};
	constexpr std::size_t chunk_size = 65536;

	struct deflater
	{
		z_stream stream{};

		deflater()
		{
			if (deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK)
				throw std::runtime_error("cannot initialize WebSocket compression");
		}

		~deflater() { deflateEnd(&stream); }
	};
}

std::vector<std::byte> x::websocket_deflate(std::span<const std::byte> data)
{
	if (data.size() <= flush_tail.size())
		return {};
	deflater codec;
	auto &stream = codec.stream;
	// A message that grows during compression can be sent without RSV1.
	std::vector<std::byte> output(data.size() + flush_tail.size());
	stream.next_in = reinterpret_cast<const Bytef *>(data.data());
	stream.avail_in = static_cast<uInt>(data.size());
	stream.next_out = reinterpret_cast<Bytef *>(output.data());
	stream.avail_out = static_cast<uInt>(output.size());
	if (deflate(&stream, Z_SYNC_FLUSH) != Z_OK)
		throw std::runtime_error("cannot compress WebSocket message");
	if (stream.avail_out == 0)
		return {};
	output.resize(output.size() - stream.avail_out - flush_tail.size());
	return output;
}

struct x::websocket_inflaters::inflater
{
	z_stream stream{};
	std::vector<std::byte> input;
	bool pending = false;
	bool final = false;

	inflater()
	{
		if (inflateInit2(&stream, -15) != Z_OK)
			throw std::runtime_error("cannot initialize WebSocket decompression");
	}

	~inflater() { inflateEnd(&stream); }
};

x::websocket_inflaters::websocket_inflaters() = default;
x::websocket_inflaters::~websocket_inflaters() = default;

std::int32_t x::websocket_inflaters::open()
{
	if (_next_id > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()))
		throw std::runtime_error("WebSocket decompression handle limit reached");
	const auto id = static_cast<std::int32_t>(_next_id++);
	_streams.emplace(id, std::make_unique<inflater>());
	return id;
}

void x::websocket_inflaters::close(std::int32_t id) { _streams.erase(id); }

void x::websocket_inflaters::feed(std::int32_t id, std::vector<std::byte> data, bool final)
{
	auto &state = *_streams.at(id);
	if (state.pending || state.final || data.size() > chunk_size)
		throw std::runtime_error("invalid WebSocket decompression input");
	state.input = std::move(data);
	state.stream.next_in = reinterpret_cast<const Bytef *>(state.input.data());
	state.stream.avail_in = static_cast<uInt>(state.input.size());
	state.pending = true;
	state.final = final;
}

std::vector<std::byte> x::websocket_inflaters::pull(std::int32_t id)
{
	auto &state = *_streams.at(id);
	if (!state.pending)
		return {};
	auto &stream = state.stream;
	std::vector<std::byte> output(chunk_size);
	stream.next_out = reinterpret_cast<Bytef *>(output.data());
	stream.avail_out = static_cast<uInt>(output.size());
	while (stream.avail_out != 0)
	{
		const auto result = inflate(&stream, Z_NO_FLUSH);
		if (result == Z_STREAM_END)
		{
			// RFC 7692 permits finished DEFLATE blocks before the flush marker.
			if (inflateReset(&stream) != Z_OK)
				throw std::runtime_error("invalid WebSocket compressed message");
			continue;
		}
		if (result != Z_OK && result != Z_BUF_ERROR)
			throw std::runtime_error("invalid WebSocket compressed message");
		if (stream.avail_out == 0)
			break;
		if (stream.avail_in != 0)
			throw std::runtime_error("invalid WebSocket compressed message");
		if (state.final)
		{
			// The wire ends at the empty stored block's header. Supply its omitted LEN and NLEN.
			if (inflateSyncPoint(&stream) != 1)
				throw std::runtime_error("invalid WebSocket compressed message");
			stream.next_in = flush_tail.data();
			stream.avail_in = static_cast<uInt>(flush_tail.size());
			if (inflate(&stream, Z_NO_FLUSH) != Z_OK || stream.avail_in != 0)
				throw std::runtime_error("invalid WebSocket compressed message");
		}
		state.pending = false;
		break;
	}
	output.resize(output.size() - stream.avail_out);
	return output;
}

bool x::websocket_inflaters::pending(std::int32_t id) const { return _streams.at(id)->pending; }
