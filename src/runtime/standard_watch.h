#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace x
{
	class directory_watches
	{
	public:
		directory_watches();
		~directory_watches();
		static bool available();
		std::int32_t open(const std::string &path, bool single_file = false);
		std::vector<std::string> poll(std::int32_t handle);
		void close(std::int32_t handle);

	private:
		struct state;
		std::unique_ptr<state> _state;
	};
}
