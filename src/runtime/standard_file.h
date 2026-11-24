#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <span>
#include <variant>
#include <vector>

namespace x
{
	class file_streams
	{
	public:
		std::int32_t open_read(const std::filesystem::path &path);
		std::int32_t open_write(const std::filesystem::path &path, bool append);
		std::vector<std::byte> read(std::int32_t handle, std::int32_t maximum);
		void seek(std::int32_t handle, std::int64_t offset);
		void write(std::int32_t handle, std::span<const std::byte> bytes);
		void flush(std::int32_t handle);
		void close(std::int32_t handle);

	private:
		using stream = std::variant<std::ifstream, std::ofstream>;
		void check_capacity() const;
		stream &lookup(std::int32_t handle);
		std::ifstream &reader(std::int32_t handle);
		std::ofstream &writer(std::int32_t handle);
		std::map<std::int32_t, stream> _streams;
		std::int64_t _next_id = 1;
	};
}
