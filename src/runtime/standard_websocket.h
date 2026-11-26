#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

namespace x
{
	std::vector<std::byte> websocket_deflate(std::span<const std::byte> data);

	class websocket_inflaters
	{
	public:
		websocket_inflaters();
		~websocket_inflaters();
		std::int32_t open();
		void close(std::int32_t id);
		void feed(std::int32_t id, std::vector<std::byte> data, bool final);
		std::vector<std::byte> pull(std::int32_t id);
		bool pending(std::int32_t id) const;

	private:
		struct inflater;
		std::uint32_t _next_id = 1;
		std::unordered_map<std::int32_t, std::unique_ptr<inflater>> _streams;
	};
}
