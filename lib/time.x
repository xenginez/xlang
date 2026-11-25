import "std.internal" as host;
import "std.async" as tasks;

public func unixMilliseconds() -> int64 { return host.wallTime(); }
public func monotonicNanoseconds() -> int64 { return host.monotonicTime(); }
public func sleep(milliseconds: int32) -> task<void> { return tasks.sleep(milliseconds); }
public func secondsToMilliseconds(seconds: int64) -> int64 { return seconds * 1000; }

public struct DateTime {
	year: int32;
	month: int32;
	day: int32;
	hour: int32;
	minute: int32;
	second: int32;
	millisecond: int32;
	offsetMinutes: int32;
}

public struct LocalDateTime {
	year: int32;
	month: int32;
	day: int32;
	hour: int32;
	minute: int32;
	second: int32;
	millisecond: int32;
}

public struct ZonedDateTime {
	local: LocalDateTime;
	zone: string;
	offsetSeconds: int32;
	unixMilliseconds: int64;
}

public enum LocalTimeChoice { Reject, Earlier, Later }

var const dayMilliseconds: int64 = 86400000;
var const maximumTimestamp: int64 = 9223372036854775807;
var const minimumTimestamp: int64 = -9223372036854775808;

public func isLeapYear(year: int32) -> bool {
	return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

public func daysInMonth(year: int32, month: int32) -> int32 {
	if (month < 1 || month > 12) { throw "calendar month must be between 1 and 12"; }
	if (month == 2) {
		if (isLeapYear(year)) { return 29; }
		return 28;
	}
	if (month == 4 || month == 6 || month == 9 || month == 11) { return 30; }
	return 31;
}

func floorDivide(value: int64, divisor: int64) -> int64 {
	var quotient = value / divisor;
	if (value % divisor < 0) { quotient--; }
	return quotient;
}

func offsetMilliseconds(offsetMinutes: int32) -> int64 {
	if (offsetMinutes <= -1440 || offsetMinutes >= 1440) { throw "UTC offset must be less than 24 hours"; }
	return cast<int64>(offsetMinutes) * 60000;
}

func localDays(date: DateTime) -> int64 {
	if (date.day < 1 || date.day > daysInMonth(date.year, date.month)) { throw "invalid calendar day"; }
	var year = cast<int64>(date.year);
	var month = cast<int64>(date.month);
	if (month <= 2) {
		year--;
		month += 9;
	} else {
		month -= 3;
	}
	var era = floorDivide(year, 400);
	var yearInEra = year - era * 400;
	var dayInYear = (153 * month + 2) / 5 + cast<int64>(date.day) - 1;
	var dayInEra = yearInEra * 365 + yearInEra / 4 - yearInEra / 100 + dayInYear;
	return era * 146097 + dayInEra - 719468;
}

func civilDate(days: int64, milliseconds: int64, offsetMinutes: int32) -> DateTime {
	var shifted = days + 719468;
	var era = floorDivide(shifted, 146097);
	var dayInEra = shifted - era * 146097;
	var yearInEra = (dayInEra - dayInEra / 1460 + dayInEra / 36524 - dayInEra / 146096) / 365;
	var year = yearInEra + era * 400;
	var dayInYear = dayInEra - (365 * yearInEra + yearInEra / 4 - yearInEra / 100);
	var marchMonth = (5 * dayInYear + 2) / 153;
	var day = dayInYear - (153 * marchMonth + 2) / 5 + 1;
	var month = marchMonth + 3;
	if (month > 12) { month -= 12; year++; }
	if (year < -2147483648 || year > 2147483647) { throw "calendar year exceeds int32 range"; }
	return DateTime(cast<int32>(year), cast<int32>(month), cast<int32>(day), cast<int32>(milliseconds / 3600000),
		cast<int32>(milliseconds / 60000 % 60), cast<int32>(milliseconds / 1000 % 60),
		cast<int32>(milliseconds % 1000), offsetMinutes);
}

func millisecondsInDay(date: DateTime) -> int64 {
	if (date.hour < 0 || date.hour > 23 || date.minute < 0 || date.minute > 59 ||
		date.second < 0 || date.second > 59 || date.millisecond < 0 || date.millisecond > 999) {
		throw "invalid calendar time";
	}
	return cast<int64>((date.hour * 3600 + date.minute * 60 + date.second) * 1000 + date.millisecond);
}

func calendarAtOffset(timestamp: int64, offset: int64, offsetMinutes: int32) -> DateTime {
	var days = floorDivide(timestamp, dayMilliseconds);
	var milliseconds = timestamp % dayMilliseconds;
	if (milliseconds < 0) { milliseconds += dayMilliseconds; }
	milliseconds += offset;
	var carry = floorDivide(milliseconds, dayMilliseconds);
	return civilDate(days + carry, milliseconds - carry * dayMilliseconds, offsetMinutes);
}

public func fromUnixMilliseconds(timestamp: int64, offsetMinutes: int32) -> DateTime {
	return calendarAtOffset(timestamp, offsetMilliseconds(offsetMinutes), offsetMinutes);
}

public func toUnixMilliseconds(date: DateTime) -> int64 {
	var milliseconds = millisecondsInDay(date) - offsetMilliseconds(date.offsetMinutes);
	var carry = floorDivide(milliseconds, dayMilliseconds);
	var days = localDays(date) + carry;
	milliseconds -= carry * dayMilliseconds;
	var earliest = floorDivide(minimumTimestamp, dayMilliseconds);
	var latest = maximumTimestamp / dayMilliseconds;
	if (days < earliest || days > latest ||
		(days == earliest && milliseconds < minimumTimestamp % dayMilliseconds + dayMilliseconds) ||
		(days == latest && milliseconds > maximumTimestamp % dayMilliseconds)) {
		throw "calendar time exceeds Unix timestamp range";
	}
	if (days == earliest) { return (days + 1) * dayMilliseconds + (milliseconds - dayMilliseconds); }
	return days * dayMilliseconds + milliseconds;
}

public func weekday(date: DateTime) -> int32 {
	var day = (localDays(date) + 3) % 7;
	if (day < 0) { day += 7; }
	return cast<int32>(day) + 1;
}

public func addDays(date: DateTime, days: int32) -> DateTime {
	offsetMilliseconds(date.offsetMinutes);
	return civilDate(localDays(date) + cast<int64>(days), millisecondsInDay(date), date.offsetMinutes);
}

public func timeZonesAvailable() -> bool { return host.timeZoneAvailable(); }

public func zonedFromUnixMilliseconds(timestamp: int64, zone: string) -> ZonedDateTime {
	var offset = host.timeZoneOffset(timestamp, zone);
	var date = calendarAtOffset(timestamp, cast<int64>(offset) * 1000, 0);
	var local = LocalDateTime(date.year, date.month, date.day, date.hour, date.minute, date.second, date.millisecond);
	return ZonedDateTime(local, zone, offset, timestamp);
}

public func zonedFromLocal(local: LocalDateTime, zone: string, choice: LocalTimeChoice) -> ZonedDateTime {
	var date = DateTime(local.year, local.month, local.day, local.hour, local.minute, local.second, local.millisecond, 0);
	var timestamp = host.timeZoneResolve(toUnixMilliseconds(date), zone, cast<int32>(choice));
	return zonedFromUnixMilliseconds(timestamp, zone);
}

public func zonedFromLocal(local: LocalDateTime, zone: string) -> ZonedDateTime {
	return zonedFromLocal(local, zone, LocalTimeChoice.Reject);
}
