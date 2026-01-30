/*!
 * \file	compiler.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/26
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include <filesystem>

namespace x
{
	class compiler
	{
	public:
		compiler() = default;
		~compiler() = default;

	public:
		void add_search_path(const std::filesystem::path &path);

	public:
		void load_source_file(const std::filesystem::path &path);
		void load_dynamic_library(const std::filesystem::path &path);
		void load_xmodule_library(const std::filesystem::path &path);
	};
}
