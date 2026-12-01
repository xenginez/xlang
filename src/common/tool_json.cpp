#include "tool_json.h"

namespace
{
	using x::json;

	bool digit(char ch) { return ch >= '0' && ch <= '9'; }

	class reader
	{
	public:
		explicit reader(std::string_view input) : _input(input) {}

		json read()
		{
			auto result = value(0);
			space();
			if (peek() != '\0' || _position != _input.size())
				fail();
			return result;
		}

	private:
		[[noreturn]] static void fail() { throw x::json_error("invalid JSON"); }

		char peek() const { return _position == _input.size() ? '\0' : _input[_position]; }

		bool take(char ch)
		{
			if (peek() != ch)
				return false;
			++_position;
			return true;
		}

		void require(char ch)
		{
			if (!take(ch))
				fail();
		}

		void space()
		{
			while (peek() == ' ' || peek() == '\r' || peek() == '\n' || peek() == '\t')
				++_position;
		}

		void literal(std::string_view token)
		{
			if (!_input.substr(_position).starts_with(token))
				fail();
			_position += token.size();
		}

		json value(unsigned depth)
		{
			if (depth > 64)
				fail();
			space();
			switch (peek())
			{
			case '"': return {string()};
			case 'n': literal("null"); return {nullptr};
			case 't': literal("true"); return {true};
			case 'f': literal("false"); return {false};
			case '[':
			{
				++_position;
				json::array result;
				space();
				if (!take(']'))
				{
					do
					{
						result.push_back(value(depth + 1));
						space();
					} while (take(','));
					require(']');
				}
				return {std::move(result)};
			}
			case '{':
			{
				++_position;
				json::object result;
				space();
				if (!take('}'))
				{
					do
					{
						space();
						auto key = string();
						space();
						require(':');
						auto item = value(depth + 1);
						if (!result.emplace(std::move(key), std::move(item)).second)
							fail();
						space();
					} while (take(','));
					require('}');
				}
				return {std::move(result)};
			}
			default: return {number()};
			}
		}

		void digits()
		{
			if (!digit(peek()))
				fail();
			do { ++_position; } while (digit(peek()));
		}

		json::number number()
		{
			const auto start = _position;
			take('-');
			if (!take('0'))
				digits();
			if (take('.'))
				digits();
			if (take('e') || take('E'))
			{
				if (!take('+'))
					take('-');
				digits();
			}
			return {std::string(_input.substr(start, _position - start))};
		}

		unsigned hex_quad()
		{
			unsigned result = 0;
			for (unsigned i = 0; i < 4; ++i)
			{
				const auto ch = peek();
				const auto nibble = digit(ch) ? ch - '0' :
					ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 :
					ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
				if (nibble < 0)
					fail();
				++_position;
				result = (result << 4) | static_cast<unsigned>(nibble);
			}
			return result;
		}

		void append_unicode(std::string &out)
		{
			auto codepoint = hex_quad();
			if (codepoint >= 0xd800 && codepoint <= 0xdbff)
			{
				literal("\\u");
				const auto low = hex_quad();
				if (low < 0xdc00 || low > 0xdfff)
					fail();
				codepoint = 0x10000 + ((codepoint - 0xd800) << 10) + (low - 0xdc00);
			}
			else if (codepoint >= 0xdc00 && codepoint <= 0xdfff)
				fail();

			if (codepoint < 0x80)
			{
				out.push_back(static_cast<char>(codepoint));
				return;
			}
			const auto bytes = codepoint < 0x800 ? 2u : codepoint < 0x10000 ? 3u : 4u;
			const auto lead = bytes == 2 ? 0xc0 : bytes == 3 ? 0xe0 : 0xf0;
			out.push_back(static_cast<char>(lead | (codepoint >> ((bytes - 1) * 6))));
			for (auto i = bytes - 1; i > 0; --i)
				out.push_back(static_cast<char>(0x80 | ((codepoint >> ((i - 1) * 6)) & 0x3f)));
		}

		std::string string()
		{
			require('"');
			std::string out;
			while (!take('"'))
			{
				const auto ch = peek();
				if (static_cast<unsigned char>(ch) < 0x20)
					fail();
				++_position;
				if (ch != '\\')
				{
					out.push_back(ch);
					continue;
				}
				const auto escape = peek();
				if (escape == '\0')
					fail();
				++_position;
				switch (escape)
				{
				case '"': case '\\': case '/': out.push_back(escape); break;
				case 'b': out.push_back('\b'); break;
				case 'f': out.push_back('\f'); break;
				case 'n': out.push_back('\n'); break;
				case 'r': out.push_back('\r'); break;
				case 't': out.push_back('\t'); break;
				case 'u': append_unicode(out); break;
				default: fail();
				}
			}
			return out;
		}

		std::string_view _input;
		std::size_t _position = 0;
	};
}

const x::json *x::json::find(std::string_view key) const
{
	if (const auto *fields = std::get_if<object>(&value))
		if (const auto it = fields->find(key); it != fields->end())
			return &it->second;
	return nullptr;
}

const std::string &x::json::string() const
{
	if (const auto *result = std::get_if<std::string>(&value))
		return *result;
	throw json_error("expected a string");
}

const x::json::array &x::json::items() const
{
	if (const auto *result = std::get_if<array>(&value))
		return *result;
	throw json_error("expected an array");
}

x::json x::parse_json(std::string_view input) { return reader(input).read(); }

std::string x::quote_json(std::string_view input)
{
	std::string out = "\"";
	constexpr std::string_view hex = "0123456789abcdef";
	for (const unsigned char ch : input)
	{
		if (ch == '"' || ch == '\\')
			out.push_back('\\');
		if (ch < 0x20)
		{
			out += "\\u00";
			out.push_back(hex[ch >> 4]);
			out.push_back(hex[ch & 15]);
		}
		else
			out.push_back(static_cast<char>(ch));
	}
	out.push_back('"');
	return out;
}
