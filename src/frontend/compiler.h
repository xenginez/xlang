#pragma once

#include <filesystem>
#include <optional>
#include <string_view>

namespace x
{
	struct compilation
	{
		bool library = false;
		std::string_view entry;
		bool create_output_directory = false;
	};

	// A missing output requests a check without writing an artifact.
	bool compile_file(const std::filesystem::path &input, std::string_view display_name,
		const std::optional<std::filesystem::path> &output, const compilation &options);
}
