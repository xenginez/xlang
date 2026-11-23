#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

namespace x
{
	class build_fingerprint
	{
	public:
		void add(std::span<const std::byte> bytes)
		{
			const auto length = static_cast<std::uint64_t>(bytes.size());
			for (unsigned shift = 0; shift < 64; shift += 8)
				add_byte(static_cast<unsigned char>(length >> shift));
			for (const auto byte : bytes)
				add_byte(std::to_integer<unsigned char>(byte));
		}

		void add(std::string_view text) { add(std::as_bytes(std::span(text))); }
		void add_path(const std::filesystem::path &path)
		{
			const auto text = path.generic_u8string();
			add(std::as_bytes(std::span(text)));
		}

		std::uint64_t value() const { return _value; }

	private:
		void add_byte(unsigned char byte) { _value = (_value ^ byte) * 1099511628211ull; }
		std::uint64_t _value = 14695981039346656037ull;
	};
}
