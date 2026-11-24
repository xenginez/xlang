#include "standard_file.h"

#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>

void x::file_streams::check_capacity() const
{
	if (_streams.size() >= 256 || _next_id > std::numeric_limits<std::int32_t>::max())
		throw std::runtime_error("open file limit exceeded");
}

std::int32_t x::file_streams::open_read(const std::filesystem::path &path)
{
	check_capacity();
	if (!std::filesystem::is_regular_file(path))
		throw std::runtime_error("expected an existing regular file");
	std::ifstream input(path, std::ios::binary);
	if (!input)
		throw std::runtime_error("cannot open file for reading");
	const auto handle = static_cast<std::int32_t>(_next_id++);
	_streams.emplace(handle, std::move(input));
	return handle;
}

std::int32_t x::file_streams::open_write(const std::filesystem::path &path, bool append)
{
	check_capacity();
	const auto status = std::filesystem::symlink_status(path);
	if (std::filesystem::exists(status) && !std::filesystem::is_regular_file(status))
		throw std::runtime_error("expected a regular file destination");
	std::ofstream output(path, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
	if (!output)
		throw std::runtime_error("cannot open file for writing");
	const auto handle = static_cast<std::int32_t>(_next_id++);
	_streams.emplace(handle, std::move(output));
	return handle;
}

x::file_streams::stream &x::file_streams::lookup(std::int32_t handle)
{
	const auto found = _streams.find(handle);
	if (found == _streams.end())
		throw std::runtime_error("file is closed");
	return found->second;
}

std::ifstream &x::file_streams::reader(std::int32_t handle)
{
	if (auto *input = std::get_if<std::ifstream>(&lookup(handle)))
		return *input;
	throw std::runtime_error("file is open for writing");
}

std::ofstream &x::file_streams::writer(std::int32_t handle)
{
	if (auto *output = std::get_if<std::ofstream>(&lookup(handle)))
		return *output;
	throw std::runtime_error("file is open for reading");
}

std::vector<std::byte> x::file_streams::read(std::int32_t handle, std::int32_t maximum)
{
	if (maximum < 1 || maximum > 1024 * 1024)
		throw std::runtime_error("file read size must be between 1 byte and 1 MiB");
	auto &input = reader(handle);
	if (input.bad())
		throw std::runtime_error("cannot read file");
	if (input.eof())
		return {};
	std::vector<std::byte> result(static_cast<std::size_t>(maximum));
	input.read(reinterpret_cast<char *>(result.data()), maximum);
	if (input.bad() || (input.fail() && !input.eof()))
		throw std::runtime_error("cannot read file");
	result.resize(static_cast<std::size_t>(input.gcount()));
	return result;
}

void x::file_streams::seek(std::int32_t handle, std::int64_t offset)
{
	if (offset < 0 || !std::in_range<std::streamoff>(offset))
		throw std::runtime_error("invalid file offset");
	auto &input = reader(handle);
	input.clear();
	if (!input.seekg(static_cast<std::streamoff>(offset)))
		throw std::runtime_error("cannot seek in file");
}

void x::file_streams::write(std::int32_t handle, std::span<const std::byte> bytes)
{
	auto &output = writer(handle);
	if (!bytes.empty() && !output.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
		throw std::runtime_error("cannot write file");
}

void x::file_streams::flush(std::int32_t handle)
{
	if (!writer(handle).flush())
		throw std::runtime_error("cannot flush file");
}

void x::file_streams::close(std::int32_t handle)
{
	if (handle == 0)
		return;
	auto file = _streams.extract(handle);
	if (file.empty())
		throw std::runtime_error("file is closed");
	std::visit([](auto &stream) {
		const auto bad_write = std::is_same_v<std::decay_t<decltype(stream)>, std::ofstream> && stream.fail();
		stream.clear();
		stream.close();
		if (bad_write || stream.fail())
			throw std::runtime_error("cannot close file");
	}, file.mapped());
}
