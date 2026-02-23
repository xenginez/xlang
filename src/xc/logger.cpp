#include "logger.h"

#include <format>
#include <iostream>

void x::logger::log_info(const std::string_view stage, std::string_view message, source_location location)
{
	std::string log_message;
	if (!location.path.empty())
	{
		log_message = std::format("[INFO] [{}] {}({}:{}): {}", stage, location.path, location.line, location.column, message);
	}
	else
	{
		log_message = std::format("[INFO] [{}] {}", stage, message);
	}
	std::cout << log_message << std::endl;
}

void x::logger::log_error(const std::string_view stage, std::string_view message, source_location location)
{
	std::string log_message;
	if (!location.path.empty())
	{
		log_message = std::format("[ERROR] [{}] {}({}:{}): {}", stage, location.path, location.line, location.column, message);
	}
	else
	{
		log_message = std::format("[ERROR] [{}] {}", stage, message);
	}
	std::cout << log_message << std::endl;
}

void x::logger::log_warning(const std::string_view stage, std::string_view message, source_location location)
{
	std::string log_message;
	if (!location.path.empty())
	{
		log_message = std::format("[WARNING] [{}] {}({}:{}): {}", stage, location.path, location.line, location.column, message);
	}
	else
	{
		log_message = std::format("[WARNING] [{}] {}", stage, message);
	}
	std::cout << log_message << std::endl;
}
