#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>

#include "project.h"

namespace x
{
	class dependency_lock
	{
	public:
		dependency_lock(const std::filesystem::path &manifest, dependency_lock_mode mode);
		std::string_view expected(std::string_view kind, std::string_view location) const;
		void record(std::string_view kind, std::string_view location, std::string_view identity);
		void verify() const;
		void write() const;

	private:
		dependency_lock_mode _mode;
		std::filesystem::path _file;
		std::map<std::string, std::string, std::less<>> _expected;
		std::map<std::string, std::string, std::less<>> _observed;
	};
}
