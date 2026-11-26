#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace x
{
	class apple_directory_watcher
	{
	public:
		apple_directory_watcher(const std::filesystem::path &root, std::filesystem::path file, bool recursive);
		~apple_directory_watcher();
		std::vector<std::string> poll();

	private:
		struct state;
		std::unique_ptr<state> _state;
	};
}
