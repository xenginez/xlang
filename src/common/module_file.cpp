#include "module_file.h"

#include <fstream>
#include <random>
#include <stdexcept>
#include <system_error>

namespace
{
	class temporary_output
	{
	public:
		explicit temporary_output(const std::filesystem::path &parent)
		{
			std::random_device random;
			for (int attempt = 0; attempt < 16; ++attempt)
			{
				auto candidate = parent / (".xlang-" + std::to_string(random()));
				if (std::filesystem::create_directory(candidate))
				{
					_directory = std::move(candidate);
					return;
				}
			}
			throw std::runtime_error("cannot create a temporary output directory");
		}

		~temporary_output()
		{
			std::error_code ignored;
			std::filesystem::remove(file(), ignored);
			std::filesystem::remove(_directory, ignored);
		}

		std::filesystem::path file() const { return _directory / "module"; }

	private:
		std::filesystem::path _directory;
	};
}

std::filesystem::path x::utf8_path(std::string_view path)
{
	return std::filesystem::path(std::u8string(path.begin(), path.end()));
}

std::vector<std::byte> x::read_file(const std::filesystem::path &path)
{
	std::ifstream input(path, std::ios::binary | std::ios::ate);
	if (!input)
		throw std::runtime_error("cannot open input file");

	const auto size = input.tellg();
	if (size < 0 || size > static_cast<std::streamoff>(module::max_file_size))
		throw std::runtime_error("cannot read input file or file exceeds 16 MiB");

	std::vector<std::byte> bytes(static_cast<std::size_t>(size));
	input.seekg(0);
	if (!bytes.empty() && !input.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(size)))
		throw std::runtime_error("cannot read input file");
	return bytes;
}

void x::write_file_atomically(const std::filesystem::path &path, std::span<const std::byte> bytes)
{
	const temporary_output temporary(path.parent_path());
	const auto file = temporary.file();
	std::ofstream output(file, std::ios::binary | std::ios::trunc);
	if (!bytes.empty())
		output.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	output.close();
	if (!output)
		throw std::runtime_error("cannot write output file");
	std::filesystem::rename(file, path);
}

void x::write_module_file(const std::filesystem::path &path, const module &mod)
{
	write_file_atomically(path, module::save_to_memory(mod));
}

void x::require_path_within(const std::filesystem::path &path, const std::filesystem::path &directory)
{
	if (directory.empty())
		return;
	const auto relative = std::filesystem::weakly_canonical(path).lexically_relative(directory);
	if (relative.empty() || *relative.begin() == "..")
		throw std::runtime_error("Git dependency path escapes its checkout");
}
