#pragma once

#include <cstdint>
#include <string_view>

namespace x
{
	bool time_zone_database_available();
	std::int32_t time_zone_offset(std::int64_t instant, std::string_view name);
	std::int64_t resolve_local_time(std::int64_t local, std::string_view name, std::int32_t choice);
}
