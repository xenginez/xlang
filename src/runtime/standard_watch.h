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
		enum class scope { directory, file, tree };
		directory_watches();
		~directory_watches();
		static bool available();
		std::int32_t open(const std::string &path, scope watch_scope = scope::directory);
		std::vector<std::string> poll(std::int32_t handle);
		void close(std::int32_t handle);

	private:
		struct state;
		std::unique_ptr<state> _state;
	};
}
