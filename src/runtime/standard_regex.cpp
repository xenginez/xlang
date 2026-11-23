#include "standard_regex.h"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#include "common/module.h"

namespace
{
	struct unicode_input
	{
		std::u32string units;
		std::vector<std::size_t> offsets;

		explicit unicode_input(std::string_view bytes, std::size_t limit)
		{
			for (std::size_t start = 0; start < bytes.size();)
			{
				if (units.size() == limit)
					throw std::runtime_error("regular expression input limit exceeded");
				const auto first = static_cast<unsigned char>(bytes[start]);
				unsigned length = 1;
				char32_t point = first;
				if (first >= 0xc2 && first <= 0xdf) { length = 2; point &= 0x1f; }
				else if (first >= 0xe0 && first <= 0xef) { length = 3; point &= 0x0f; }
				else if (first >= 0xf0 && first <= 0xf4) { length = 4; point &= 7; }
				else if (first > 0x7f)
					throw std::runtime_error("invalid UTF-8 in regular expression input");
				if (length > bytes.size() - start)
					throw std::runtime_error("truncated UTF-8 in regular expression input");
				for (unsigned index = 1; index < length; ++index)
				{
					const auto unit = static_cast<unsigned char>(bytes[start + index]);
					if ((unit & 0xc0) != 0x80)
						throw std::runtime_error("invalid UTF-8 in regular expression input");
					point = (point << 6) | (unit & 63);
				}
				constexpr char32_t minimum[] = {0, 0, 128, 2048, 65536};
				if (point < minimum[length] || point > 0x10ffff || (point >= 0xd800 && point <= 0xdfff))
					throw std::runtime_error("invalid UTF-8 in regular expression input");
				units.push_back(point);
				offsets.push_back(start);
				start += length;
			}
			offsets.push_back(bytes.size());
		}
	};

	enum class operation { accept, character, any, charset, split, branch, begin, end };
	using range = std::pair<char32_t, char32_t>;
	struct state
	{
		operation op;
		int next = -1;
		int alt = -1;
		char32_t literal = 0;
		std::vector<range> ranges;
		bool inverted = false;
	};
	struct edge { int from; bool alternate; };
	struct fragment { int start; std::vector<edge> exits; };

	class pattern
	{
	public:
		explicit pattern(std::string_view text)
		{
			const unicode_input decoded(text, 512);
			_source = decoded.units;
			auto body = alternatives(0);
			if (peek() != eof)
				error("unexpected pattern terminator");
			patch(body.exits, add({operation::accept}));
			_start = body.start;
			_source = {};
		}

		std::optional<std::size_t> match_from(std::u32string_view input, std::size_t start, std::size_t &budget) const
		{
			std::vector<int> pending{_start};
			std::vector<int> next;
			std::vector<unsigned char> visited(_states.size());
			std::optional<std::size_t> longest;
			for (auto position = start; !pending.empty(); ++position)
			{
				std::ranges::fill(visited, 0);
				while (!pending.empty())
				{
					const auto index = pending.back();
					pending.pop_back();
					if (visited[index])
						continue;
					visited[index] = 1;
					const auto &node = _states[index];
					const auto cost = 1 + node.ranges.size();
					if (budget < cost)
						throw std::runtime_error("regular expression work limit exceeded");
					budget -= cost;
					switch (node.op)
					{
					case operation::accept: longest = position; break;
					case operation::split: pending.push_back(node.alt); [[fallthrough]];
					case operation::branch: pending.push_back(node.next); break;
					case operation::begin: if (position == 0) pending.push_back(node.next); break;
					case operation::end: if (position == input.size()) pending.push_back(node.next); break;
					default:
						if (position < input.size() && accepts(node, input[position]))
							next.push_back(node.next);
						break;
					}
				}
				pending.swap(next);
			}
			return longest;
		}

		std::optional<std::pair<std::size_t, std::size_t>> search(std::u32string_view input,
			std::size_t start, std::size_t &budget) const
		{
			for (; start <= input.size(); ++start)
				if (const auto end = match_from(input, start, budget))
					return std::pair{start, *end};
			return {};
		}

	private:
		static constexpr char32_t eof = static_cast<char32_t>(-1);
		[[noreturn]] static void error(const char *message)
		{
			throw std::runtime_error(std::string("invalid regular expression: ") + message);
		}
		static bool accepts(const state &node, char32_t input)
		{
			if (node.op == operation::character) return input == node.literal;
			if (node.op == operation::any) return input != U'\n' && input != U'\r';
			const bool inside = std::ranges::any_of(node.ranges,
				[input](const range &item) { return item.first <= input && input <= item.second; });
			return inside != node.inverted;
		}
		int add(state node)
		{
			const auto index = static_cast<int>(_states.size());
			_states.push_back(std::move(node));
			return index;
		}
		void patch(const std::vector<edge> &edges, int destination)
		{
			for (const auto &item : edges)
				(item.alternate ? _states[item.from].alt : _states[item.from].next) = destination;
		}
		fragment single(state node)
		{
			const auto index = add(std::move(node));
			return {index, {{index, false}}};
		}
		char32_t peek() const { return _position < _source.size() ? _source[_position] : eof; }
		char32_t take()
		{
			if (peek() == eof) error("unexpected end");
			return _source[_position++];
		}
		bool consume(char32_t expected)
		{
			if (peek() != expected) return false;
			++_position;
			return true;
		}
		fragment alternatives(unsigned depth)
		{
			auto left = sequence(depth);
			while (consume(U'|'))
			{
				auto right = sequence(depth);
				left.start = add({operation::split, left.start, right.start});
				left.exits.insert(left.exits.end(), right.exits.begin(), right.exits.end());
			}
			return left;
		}
		fragment sequence(unsigned depth)
		{
			std::optional<fragment> result;
			while (peek() != eof && peek() != U'|' && peek() != U')')
			{
				auto next = repeated(depth);
				if (result)
				{
					patch(result->exits, next.start);
					result->exits = std::move(next.exits);
				}
				else result = std::move(next);
			}
			return result ? std::move(*result) : single({operation::branch});
		}
		fragment repeated(unsigned depth)
		{
			auto body = atom(depth);
			const auto repeat = peek();
			if (repeat != U'*' && repeat != U'+' && repeat != U'?')
				return body;
			take();
			const auto split = add({operation::split, body.start});
			if (repeat == U'?')
			{
				body.start = split;
				body.exits.push_back({split, true});
			}
			else
			{
				patch(body.exits, split);
				body.exits = {{split, true}};
				if (repeat == U'*') body.start = split;
			}
			return body;
		}
		static std::vector<range> escaped_class(char32_t unit)
		{
			switch (unit)
			{
			case U'd': return {{U'0', U'9'}};
			case U'w': return {{U'0', U'9'}, {U'A', U'Z'}, {U'a', U'z'}, {U'_', U'_'}};
			case U's': return {{U'\t', U'\r'}, {U' ', U' '}};
			default: return {};
			}
		}
		static char32_t escaped_literal(char32_t unit)
		{
			if (unit == U'n') return U'\n';
			if (unit == U'r') return U'\r';
			if (unit == U't') return U'\t';
			if (std::u32string_view(U"\\.*+?()[]{}|^$-").find(unit) == std::u32string_view::npos)
				error("unsupported escape");
			return unit;
		}
		char32_t set_character()
		{
			const auto unit = take();
			return unit == U'\\' ? escaped_literal(take()) : unit;
		}
		fragment charset()
		{
			state node{operation::charset};
			node.inverted = consume(U'^');
			while (peek() != U']')
			{
				if (peek() == U'\\' && _position + 1 < _source.size())
				{
					const auto group = escaped_class(_source[_position + 1]);
					if (!group.empty())
					{
						_position += 2;
						node.ranges.insert(node.ranges.end(), group.begin(), group.end());
						continue;
					}
				}
				const auto first = set_character();
				auto last = first;
				if (peek() == U'-' && _position + 1 < _source.size() && _source[_position + 1] != U']')
				{
					take();
					last = set_character();
					if (last < first) error("reversed character range");
				}
				node.ranges.push_back({first, last});
			}
			take();
			if (node.ranges.empty()) error("empty character class");
			return single(std::move(node));
		}
		fragment atom(unsigned depth)
		{
			auto unit = take();
			switch (unit)
			{
			case U'(':
			{
				if (depth == 64) error("nesting limit exceeded");
				auto group = alternatives(depth + 1);
				if (!consume(U')')) error("unclosed group");
				return group;
			}
			case U'[': return charset();
			case U'.': return single({operation::any});
			case U'^': return single({operation::begin});
			case U'$': return single({operation::end});
			case U'*': case U'?': case U'+': case U'{': case U'}': case U']':
				error("unexpected metacharacter");
			case U'\\':
			{
				unit = take();
				auto ranges = escaped_class(unit);
				if (!ranges.empty())
					return single({operation::charset, -1, -1, 0, std::move(ranges)});
				unit = escaped_literal(unit);
				break;
			}
			}
			return single({operation::character, -1, -1, unit});
		}

		std::u32string_view _source;
		std::size_t _position = 0;
		std::vector<state> _states;
		int _start = -1;
	};

	constexpr std::size_t input_limit = 1024 * 1024;
	constexpr std::size_t work_limit = 16 * input_limit;
}

bool x::regex_matches(std::string_view expression, std::string_view text)
{
	const pattern compiled(expression);
	const unicode_input input(text, input_limit);
	auto budget = work_limit;
	return compiled.match_from(input.units, 0, budget) == input.units.size();
}

std::int32_t x::regex_search(std::string_view expression, std::string_view text)
{
	const pattern compiled(expression);
	const unicode_input input(text, input_limit);
	auto budget = work_limit;
	const auto match = compiled.search(input.units, 0, budget);
	return match ? static_cast<std::int32_t>(input.offsets[match->first]) : -1;
}

std::string x::regex_replace(std::string_view expression, std::string_view text, std::string_view replacement)
{
	const pattern compiled(expression);
	const unicode_input input(text, input_limit);
	unicode_input(replacement, input_limit);
	auto budget = work_limit;
	std::string result;
	const auto append = [&](std::string_view part) {
		if (part.size() > module::max_file_size - result.size())
			throw std::runtime_error("regular expression replacement exceeds 16 MiB");
		result += part;
	};
	std::size_t emitted = 0;
	for (std::size_t cursor = 0; cursor <= input.units.size();)
	{
		const auto match = compiled.search(input.units, cursor, budget);
		if (!match) break;
		const auto [start, end] = *match;
		append(text.substr(emitted, input.offsets[start] - emitted));
		append(replacement);
		emitted = input.offsets[end];
		cursor = end == start ? end + 1 : end;
	}
	append(text.substr(emitted));
	return result;
}
