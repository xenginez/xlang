#include "standard_time.h"

#include <chrono>
#include <limits>
#include <stdexcept>
#include <string>

namespace
{
	using namespace std::chrono;

	bool is_utc(std::string_view name) { return name == "UTC" || name == "Etc/UTC"; }

#if __cpp_lib_chrono >= 201907L
	const time_zone &locate_time_zone(std::string_view name)
	{
		const auto &database = get_tzdb();
		try { return *database.locate_zone(name); }
		catch (const std::runtime_error &) { throw std::runtime_error("unknown IANA time zone: " + std::string(name)); }
	}
#endif
}

bool x::time_zone_database_available()
{
#if __cpp_lib_chrono >= 201907L
	try { return !get_tzdb().zones.empty(); }
	catch (const std::runtime_error &) { return false; }
#else
	return false;
#endif
}

std::int32_t x::time_zone_offset(std::int64_t instant, std::string_view name)
{
	if (is_utc(name)) return 0;
#if __cpp_lib_chrono >= 201907L
	const auto info = locate_time_zone(name).get_info(sys_time<milliseconds>{milliseconds{instant}});
	return static_cast<std::int32_t>(info.offset.count());
#else
	throw std::runtime_error("IANA time zone database is unavailable");
#endif
}

std::int64_t x::resolve_local_time(std::int64_t local, std::string_view name, std::int32_t choice)
{
	if (choice < 0 || choice > 2) throw std::runtime_error("invalid local time choice");
	if (is_utc(name)) return local;
#if __cpp_lib_chrono >= 201907L
	const auto info = locate_time_zone(name).get_info(local_time<milliseconds>{milliseconds{local}});
	if (info.result == local_info::nonexistent)
		throw std::runtime_error("local time does not exist in time zone: " + std::string(name));
	if (info.result == local_info::ambiguous && choice == 0)
		throw std::runtime_error("local time is ambiguous in time zone: " + std::string(name));
	const auto &selected = info.result == local_info::ambiguous && choice == 2 ? info.second : info.first;
	const auto offset = duration_cast<milliseconds>(selected.offset).count();
	if ((offset > 0 && local < std::numeric_limits<std::int64_t>::min() + offset) ||
		(offset < 0 && local > std::numeric_limits<std::int64_t>::max() + offset))
		throw std::runtime_error("calendar time exceeds Unix timestamp range");
	return local - offset;
#else
	throw std::runtime_error("IANA time zone database is unavailable");
#endif
}
