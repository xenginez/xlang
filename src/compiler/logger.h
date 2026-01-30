/*!
 * \file	logger.h
 *
 * \author	ZhengYuanQing
 * \date	2026/01/10
 * \email	zhengyuanqing.95@gmail.com
 *
 */
#pragma once

#include <string>
#include <locale>

namespace x
{
	class logger
	{
	public:
		struct source_location
		{
			std::string path = "";
			size_t line = 0;
			size_t column = 0;
		};

	public:
		static void log_info(const std::string_view stage, std::string_view message, source_location location = {});
		static void log_error(const std::string_view stage, std::string_view message, source_location location = {});
		static void log_warning(const std::string_view stage, std::string_view message, source_location location = {});
	};
}
