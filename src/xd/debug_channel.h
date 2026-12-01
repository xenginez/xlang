#pragma once

#include <optional>
#include <string>
#include <string_view>

class debug_channel
{
public:
	std::optional<std::string> read(bool wait);
	bool closed() const { return _closed; }
	void send(std::string_view message) const;

private:
	std::string _input;
	bool _closed = false;
};
