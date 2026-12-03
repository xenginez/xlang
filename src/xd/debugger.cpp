#include "debugger.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <utility>

#include "debug_channel.h"
#include "common/bytecode.h"
#include "common/tool_json.h"
#include "common/module_file.h"
#include "common/module_interface.h"
#include "runtime/interpreter.h"

namespace
{
	struct source_location
	{
		std::string_view file;
		std::uint32_t offset;
		std::uint32_t line;
		std::uint32_t column;
	};

	struct named_slot
	{
		std::uint32_t index;
		std::string_view name;
	};

	class debug_symbols
	{
	public:
		explicit debug_symbols(const x::module &module)
		{
			bool present = false;
			std::set<std::string_view> seen_names;
			for (const auto &record : module._custom.entries)
			{
				if (record.name == x::debug_names_section_name || record.name == x::debug_slots_section_name)
				{
					if (!seen_names.insert(record.name).second)
						throw std::runtime_error("duplicate debug name record");
					read_names(module, record, record.name == x::debug_slots_section_name);
					continue;
				}
				if (record.name != x::source_locations_section_name)
					continue;
				if (present || record.data.size() % (5 * sizeof(std::uint32_t)) != 0)
					throw std::runtime_error("invalid source location record");
				present = true;

				int position = 0;
				const auto read = [&] {
					std::uint32_t word;
					position += x::module::read_u32(record.data, position, word);
					return word;
				};
				while (static_cast<std::size_t>(position) < record.data.size())
				{
					const auto function = read();
					const auto file = read();
					const auto offset = read();
					const auto line = read();
					const auto column = read();
					if (function >= module._function.entries.size() || file >= module._string.strings.size())
						throw std::runtime_error("invalid source location index");
					const auto &name = module._string.strings[file];
					const auto code = module._function.entries[function].code_index;
					auto &entries = _functions[function];
					if (name.empty() || name.find('\0') != std::string::npos || offset < x::bytecode_header_size ||
						code >= module._code.entries.size() || offset >= module._code.entries[code].code.size() ||
						(!entries.empty() && (offset <= entries.back().offset || entries.back().file != name)))
						throw std::runtime_error("invalid bytecode source location");
					entries.push_back({name, offset, line, column});
				}
			}
		}

		bool empty() const { return _functions.empty(); }

		std::string_view function_name(std::size_t function, std::string_view fallback) const
		{
			const auto found = _names.find(function);
			return found == _names.end() ? fallback : found->second;
		}

		bool has_name(std::string_view name) const
		{
			return std::ranges::any_of(_names, [name](const auto &entry) { return entry.second == name; });
		}

		bool has_names(std::size_t function) const { return _names.contains(function); }

		std::span<const named_slot> variables(std::size_t function, x::debug_slots kind) const
		{
			const auto found = _variables.find({function, kind});
			if (found == _variables.end())
				return {};
			return found->second;
		}

		const source_location *find(std::size_t function, std::uint32_t offset) const
		{
			const auto found = _functions.find(function);
			if (found == _functions.end())
				return nullptr;
			const auto &entries = found->second;
			const auto next = std::ranges::upper_bound(entries, offset, {}, &source_location::offset);
			return next != entries.begin() && (next - 1)->line != 0 ? &*(next - 1) : nullptr;
		}

		template<class Match>
		bool contains_line(std::uint32_t line, Match matches_file) const
		{
			for (const auto &[index, entries] : _functions)
				if (matches_file(entries.front().file) &&
					std::ranges::any_of(entries, [line](const auto &entry) { return line == entry.line; }))
					return true;
			return false;
		}

	private:
		void read_names(const x::module &module, const x::module::custom_section::entry &record, bool slots)
		{
			if (record.data.size() % ((slots ? 4 : 2) * sizeof(std::uint32_t)) != 0)
				throw std::runtime_error("invalid debug name record");
			int offset = 0;
			const auto read = [&] {
				std::uint32_t word;
				offset += x::module::read_u32(record.data, offset, word);
				return word;
			};
			while (static_cast<std::size_t>(offset) < record.data.size())
			{
				const auto function = read();
				const auto index = read();
				if (function >= module._function.entries.size() || index >= module._string.strings.size())
					throw std::runtime_error("invalid debug name index");
				const auto &name = module._string.strings[index];
				if (name.empty())
					throw std::runtime_error("empty debug name");
				if (!slots)
				{
					if (!_names.emplace(function, name).second)
						throw std::runtime_error("duplicate debug function name");
					continue;
				}
				const auto kind = read();
				const auto slot = read();
				if (kind > 1)
					throw std::runtime_error("invalid debug variable kind");
				auto &entries = _variables[{function, kind == 0 ? x::debug_slots::arguments : x::debug_slots::locals}];
				if (!entries.empty() && slot <= entries.back().index)
					throw std::runtime_error("unordered debug variables");
				entries.push_back({slot, name});
			}
		}

		std::map<std::size_t, std::vector<source_location>> _functions;
		std::map<std::size_t, std::string_view> _names;
		std::map<std::pair<std::size_t, x::debug_slots>, std::vector<named_slot>> _variables;
	};

	std::filesystem::path absolute_source(std::string_view file)
	{
		const auto path = x::utf8_path(file);
		std::error_code error;
		auto canonical = std::filesystem::weakly_canonical(std::filesystem::absolute(path), error);
		return error ? std::filesystem::absolute(path).lexically_normal() : canonical;
	}

	const x::json &required(const x::json &value, std::string_view key)
	{
		if (const auto *item = value.find(key))
			return *item;
		throw x::json_error("missing debugger field " + std::string(key));
	}

	std::uint32_t number(const x::json &value)
	{
		if (const auto *item = std::get_if<x::json::number>(&value.value))
		{
			std::uint32_t parsed;
			const auto &text = item->spelling;
			const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed);
			if (result.ec == std::errc{} && result.ptr == text.data() + text.size())
				return parsed;
		}
		throw x::json_error("expected an unsigned debugger integer");
	}

	bool flag(const x::json &request, std::string_view key)
	{
		if (const auto *item = request.find(key))
			if (const auto *value = std::get_if<bool>(&item->value))
				return *value;
		return false;
	}

	std::string_view json_bool(bool value) { return value ? "true" : "false"; }

	class debugger
	{
	public:
		debugger(const x::module &module, bool machine)
			: _initial_locations(module), _functions(x::module_function_names(module)), _machine(machine), _started(!machine)
		{
			if (_machine)
				_channel.send(R"({"event":"ready","version":1})");
		}

		bool observe(const x::debug_instruction &state)
		{
			if (state.waiting && !_machine)
				return true;
			if (state.replacement && state.replacement != _replacement)
			{
				_replacement_locations.emplace(*state.replacement);
				_replacement = state.replacement;
			}
			const auto &locations = state.replacement ? *_replacement_locations : _initial_locations;
			const auto *source = state.depth ? locations.find(state.function, state.offset) : nullptr;
			const position point{state.task, state.depth, state.function, state.offset, source ? source->line : 0};

			if (_machine && (state.waiting || !_started || ++_instructions == 128))
			{
				_instructions = 0;
				if (!read_commands(state, locations, point, !_started, false))
					return false;
			}

			const bool pause = std::exchange(_pause, false);
			if (state.waiting && !pause)
				return true;

			std::string_view reason;
			if (!state.waiting && at_breakpoint(state, locations, point, source))
				reason = "breakpoint";
			else if (pause)
				reason = "pause";
			else if (_mode == mode::entry && (source || locations.empty()))
				reason = "entry";
			else if (should_step(point, source != nullptr))
				reason = "step";
			if (reason.empty())
				return true;

			std::cout.flush();
			if (_machine)
			{
				_channel.send(std::format(R"({{"event":"stopped","reason":{},"task":{},"depth":{}}})",
					x::quote_json(reason), state.task, state.depth));
				return read_commands(state, locations, point, true, true);
			}
			return interact(state, source, locations, point);
		}

	private:
		enum class mode { running, entry, source, next, out, instruction };
		enum class command_result { stay, resume, quit };
		struct stopped_variables
		{
			std::map<const void *, std::uint32_t> references;
			std::map<std::uint32_t, x::debug_value> values;
		};

		struct position
		{
			std::uint64_t task;
			std::size_t depth;
			std::size_t function;
			std::uint32_t offset;
			std::uint32_t line;

			bool same_line(const position &other) const
			{
				return task == other.task && depth == other.depth && function == other.function && line == other.line;
			}
		};

		bool at_breakpoint(const x::debug_instruction &state, const debug_symbols &locations,
			const position &point, const source_location *source)
		{
			const auto [previous, first_instruction] = _previous.try_emplace(state.task, point);
			const auto same_line = !first_instruction && point.same_line(previous->second);
			const bool source_break = source && source->offset == state.offset &&
				(!same_line || state.offset <= previous->second.offset) && matching_breakpoint(*source);
			previous->second = point;
			return source_break || (state.offset == x::bytecode_header_size &&
				(_function_breaks.contains(state.name) || _function_breaks.contains(locations.function_name(state.function, state.name))));
		}

		bool should_step(const position &point, bool has_source) const
		{
			const bool advanced = !_step_from.line || (has_source && !point.same_line(_step_from));
			const bool same_task = point.task == _step_from.task;
			if (_mode == mode::instruction) return same_task;
			if (_mode == mode::source) return same_task && advanced;
			if (_mode == mode::next) return same_task && point.depth <= _step_from.depth && (_instruction_step || advanced);
			if (_mode == mode::out) return same_task && point.depth < _step_from.depth && (_instruction_step || advanced);
			return false;
		}

		static void print_position(const x::debug_instruction &state, const source_location *source, std::string_view name)
		{
			if (source)
				std::cerr << std::format("{}:{}:{} ", source->file, source->line, source->column);
			std::cerr << std::format("task={} depth={} fn=#{}{}{} {:04}  {}\n", state.task, state.depth, state.function,
				name.empty() ? "" : " ", name, state.offset, x::format_instruction(state.instruction));
		}

		bool interact(const x::debug_instruction &state, const source_location *source,
			const debug_symbols &locations, const position &point)
		{
			print_position(state, source, locations.function_name(state.function, state.name));
			for (std::string input;;)
			{
				std::cerr << "(xd) " << std::flush;
				if (!std::getline(std::cin, input))
					return false;
				std::istringstream words(input);
				std::string command;
				words >> command;
				if (command == "continue" || command == "c")
				{
					_mode = mode::running;
					return true;
				}
				if (command == "step" || command == "s")
				{
					_mode = mode::source;
					_step_from = point;
					return true;
				}
				if (command == "stepi" || command == "si")
				{
					_mode = mode::instruction;
					return true;
				}
				if (command == "quit" || command == "q")
					return false;
				if (command == "backtrace" || command == "bt")
				{
					for (std::size_t depth = 0; depth < state.depth; ++depth)
					{
						const auto frame = state.frame_at(depth);
						std::cerr << '#' << depth << " fn=#" << frame.function << ' ' << function_name(frame) << '\n';
					}
				}
				else if (command == "locals")
				{
					const auto frame = state.frame_at(0);
					bool printed = false;
					for (auto kind : {x::debug_slots::arguments, x::debug_slots::locals})
					{
						const auto named = visible_variables(state, frame, 0, kind);
						const auto count = variable_count(frame, kind, named);
						for (std::size_t i = 0; i < count; ++i)
						{
							const auto [name, value] = variable(state, 0, kind, i, named);
							std::cerr << name << " = " << value.text << '\n';
							printed = true;
						}
					}
					if (!printed)
						std::cerr << "No arguments or initialized local variables.\n";
				}
				else if (command == "break" || command == "b")
				{
					std::string target;
					std::getline(words >> std::ws, target);
					set_breakpoint(std::move(target), locations);
				}
				else if (command == "clear")
				{
					_source_breaks.clear();
					_function_breaks.clear();
				}
				else if (command == "help" || command == "h")
					std::cerr << "break FILE:LINE | break FUNCTION | clear | continue | step | stepi | backtrace | locals | quit\n";
				else if (!command.empty())
					std::cerr << "Unknown command. Use help for available commands.\n";
			}
		}

		bool read_commands(const x::debug_instruction &state, const debug_symbols &locations,
			const position &point, bool wait, bool stopped)
		{
			// Views point into the halted VM and must be released before execution resumes.
			stopped_variables seen;
			while (const auto message = _channel.read(wait))
			{
				std::uint32_t id = 0;
				try
				{
					const auto request = x::parse_json(*message);
					id = number(required(request, "id"));
					std::string body = "{}";
					const auto result = handle_command(request, state, locations, point, stopped, seen, body);
					_channel.send(std::format(R"({{"id":{},"body":{}}})", id, body));
					if (result != command_result::stay)
						return result == command_result::resume;
				}
				catch (const x::json_error &error)
				{
					_channel.send(std::format(R"({{"id":{},"error":{}}})", id, x::quote_json(error.what())));
				}
			}
			return !_channel.closed();
		}

		command_result handle_command(const x::json &request, const x::debug_instruction &state,
			const debug_symbols &locations, const position &point, bool stopped, stopped_variables &seen, std::string &body)
		{
			const auto &command = required(request, "command").string();
			if (command == "quit")
				return command_result::quit;
			if (command == "setBreakpoints")
				body = set_source_breakpoints(request, locations);
			else if (command == "setFunctionBreakpoints")
				body = set_function_breakpoints(required(request, "names").items());
			else if (command == "run" && !_started)
			{
				_started = true;
				_mode = flag(request, "stopOnEntry") ? mode::entry : mode::running;
				return command_result::resume;
			}
			else if (command == "pause" && _started)
			{
				if (!stopped) _pause = true;
			}
			else if (stopped)
			{
				if (command == "stack")
					body = stack(state, number(required(request, "start")), number(required(request, "count")));
				else if (command == "variables")
					body = variables(state, request, seen);
				else
				{
					if (command == "continue") _mode = mode::running;
					else if (command == "next") _mode = mode::next;
					else if (command == "stepOut") _mode = mode::out;
					else if (command == "stepIn") _mode = flag(request, "instruction") ? mode::instruction : mode::source;
					else throw x::json_error("unsupported debugger command");
					_step_from = point;
					_instruction_step = flag(request, "instruction");
					return command_result::resume;
				}
			}
			else
				throw x::json_error("debugger command requires a stopped program");
			return command_result::stay;
		}

		std::string set_source_breakpoints(const x::json &request, const debug_symbols &locations)
		{
			const auto &filename = required(request, "path").string();
			if (filename.empty() || filename.find('\0') != std::string::npos)
				throw x::json_error("invalid breakpoint path");
			const auto file = absolute_source(filename);
			const auto &lines = required(request, "lines").items();
			std::set<std::uint32_t> accepted;
			std::string result = R"({"verified":[)";
			bool comma = false;
			for (const auto &requested : lines)
			{
				const auto line = number(requested);
				const bool verified = line && locations.contains_line(line, [&](auto name) { return source_path(name) == file; });
				if (verified)
					accepted.insert(line);
				if (std::exchange(comma, true))
					result += ',';
				result += json_bool(verified);
			}
			if (accepted.empty())
				_source_breaks.erase(file);
			else
				_source_breaks[file] = std::move(accepted);
			return result + "]}";
		}

		std::string set_function_breakpoints(const x::json::array &names)
		{
			std::set<std::string, std::less<>> accepted;
			std::string result = R"({"verified":[)";
			bool comma = false;
			for (const auto &entry : names)
			{
				const auto &name = entry.string();
				const bool verified = has_function(name);
				if (verified)
					accepted.insert(name);
				if (std::exchange(comma, true))
					result += ',';
				result += json_bool(verified);
			}
			_function_breaks = std::move(accepted);
			return result + "]}";
		}

		template<class Read>
		auto from_image(const x::debug_frame &frame, Read read) const
		{
			if (!frame.image)
				return read(_initial_locations);
			if (frame.image == _replacement)
				return read(*_replacement_locations);
			return read(debug_symbols(*frame.image));
		}

		std::string_view function_name(const x::debug_frame &frame) const
		{
			return from_image(frame, [&](const debug_symbols &symbols) {
				return symbols.function_name(frame.function, frame.name);
			});
		}

		using variable_list = std::optional<std::vector<named_slot>>;

		variable_list visible_variables(const x::debug_instruction &state, const x::debug_frame &frame,
			std::size_t depth, x::debug_slots kind) const
		{
			return from_image(frame, [&](const debug_symbols &symbols) -> variable_list {
				if (!symbols.has_names(frame.function))
					return {};
				std::vector<named_slot> result;
				const auto limit = kind == x::debug_slots::arguments ? frame.arguments : frame.locals;
				for (const auto slot : symbols.variables(frame.function, kind))
				{
					if (slot.index >= limit)
						throw std::runtime_error("debug variable slot is out of range");
					if (state.slot_initialized(depth, kind, slot.index))
						result.push_back(slot);
				}
				return result;
			});
		}

		static std::size_t variable_count(const x::debug_frame &frame, x::debug_slots kind, const variable_list &names)
		{
			return names ? names->size() : kind == x::debug_slots::arguments ? frame.arguments : frame.locals;
		}

		static std::pair<std::string, x::debug_value> variable(const x::debug_instruction &state, std::size_t depth,
			x::debug_slots kind, std::size_t index, const variable_list &names)
		{
			if (!names)
				return {std::format("{}[{}]", kind == x::debug_slots::arguments ? "arg" : "local", index),
					state.slot_at(depth, kind, index)};
			const auto slot = names->at(index);
			auto name = std::string(slot.name);
			if (std::ranges::count(*names, slot.name, &named_slot::name) > 1)
				name += std::format(" [slot {}]", slot.index);
			return {std::move(name), state.slot_at(depth, kind, slot.index)};
		}

		std::string frame_source(const x::debug_frame &frame) const
		{
			const auto describe = [&](const debug_symbols &locations) -> std::string {
				if (const auto *source = locations.find(frame.function, frame.offset))
					return std::format(R"(,"path":{},"line":{},"column":{})", x::quote_json(source->file), source->line, source->column);
				return {};
			};
			return from_image(frame, describe);
		}

		std::string stack(const x::debug_instruction &state, std::size_t start, std::size_t count) const
		{
			std::string result = std::format(R"({{"total":{},"frames":[)", state.depth);
			const auto end = count ? std::min(state.depth, start + count) : state.depth;
			for (auto depth = start; depth < end; ++depth)
			{
				if (depth != start) result += ',';
				const auto frame = state.frame_at(depth);
				const auto name = function_name(frame);
				const auto args = visible_variables(state, frame, depth, x::debug_slots::arguments);
				const auto locals = visible_variables(state, frame, depth, x::debug_slots::locals);
				result += std::format(R"({{"index":{},"name":{},"arguments":{},"locals":{}{}}})", depth,
					x::quote_json(name.empty() ? std::format("Function #{}", frame.function) : std::string(name)),
					variable_count(frame, x::debug_slots::arguments, args), variable_count(frame, x::debug_slots::locals, locals), frame_source(frame));
			}
			return result + "]}";
		}

		void append_variable(std::string &output, std::string_view name, const x::debug_value &value, stopped_variables &seen)
		{
			if (output.back() != '[')
				output += ',';
			output += std::format(R"({{"name":{},"value":{})", x::quote_json(name), x::quote_json(value.text));
			if (!value.type.empty())
				output += ",\"type\":" + x::quote_json(value.type);
			if (value.children != 0)
			{
				auto found = seen.references.find(value.identity);
				if (found == seen.references.end())
				{
					if (_next_variable_reference == UINT32_MAX)
						throw x::json_error("debug variable reference limit exceeded");
					found = seen.references.emplace(value.identity, ++_next_variable_reference).first;
					seen.values.emplace(found->second, value);
				}
				output += std::format(R"(,"reference":{},"{}":{})", found->second,
					value.indexed ? "indexedVariables" : "namedVariables", value.children);
			}
			output += '}';
		}

		std::string variables(const x::debug_instruction &state, const x::json &request, stopped_variables &seen)
		{
			const auto start = static_cast<std::size_t>(number(required(request, "start")));
			const auto requested_count = number(required(request, "count"));
			const auto count = std::min<std::size_t>(requested_count ? requested_count : 4096, 4096);
			const auto *requested_filter = request.find("filter");
			const auto filter = requested_filter ? std::string_view(requested_filter->string()) : std::string_view{};
			if (requested_filter && filter != "named" && filter != "indexed")
				throw x::json_error("invalid debug variable filter");
			const auto end_at = [&](std::size_t total) {
				return start < total ? start + std::min(count, total - start) : start;
			};
			std::string result = R"({"variables":[)";
			if (const auto *reference = request.find("reference"))
			{
				const auto parent = seen.values.find(number(*reference));
				if (parent == seen.values.end())
					throw x::json_error("debug variable reference is no longer available");
				const auto &value = parent->second;
				if (filter.empty() || (filter == "indexed") == value.indexed)
					for (auto i = start, end = end_at(value.children); i < end; ++i)
					{
						const auto child = value.child_at(i);
						append_variable(result, child.name, child, seen);
					}
				return result + "]}";
			}
			const auto depth = number(required(request, "frame"));
			if (depth >= state.depth)
				throw x::json_error("debug stack frame is unavailable");
			const auto &kind = required(request, "kind").string();
			if (kind != "arguments" && kind != "locals")
				throw x::json_error("invalid debug variable scope");
			if (filter == "indexed")
				return result + "]}";
			const auto frame = state.frame_at(depth);
			const auto scope = kind == "arguments" ? x::debug_slots::arguments : x::debug_slots::locals;
			const auto names = visible_variables(state, frame, depth, scope);
			for (auto i = start, end = end_at(variable_count(frame, scope, names)); i < end; ++i)
			{
				const auto [name, value] = variable(state, depth, scope, i, names);
				append_variable(result, name, value, seen);
			}
			return result + "]}";
		}

		const std::filesystem::path &source_path(std::string_view file)
		{
			if (const auto found = _paths.find(file); found != _paths.end())
				return found->second;
			return _paths.emplace(std::string(file), absolute_source(file)).first->second;
		}

		bool matching_breakpoint(const source_location &source)
		{
			if (_source_breaks.empty())
				return false;
			const auto found = _source_breaks.find(source_path(source.file));
			return found != _source_breaks.end() && found->second.contains(source.line);
		}

		bool has_function(std::string_view name) const
		{
			return !name.empty() && (std::ranges::find(_functions, name) != _functions.end() || _initial_locations.has_name(name));
		}

		void set_breakpoint(std::string target, const debug_symbols &locations)
		{
			if (const auto end = target.find_last_not_of(" \t\r"); end != std::string::npos)
				target.resize(end + 1);
			if (has_function(target))
			{
				_function_breaks.insert(target);
				std::cerr << "Breakpoint set at " << target << '\n';
				return;
			}

			const auto colon = target.rfind(':');
			std::uint32_t line = 0;
			if (colon != std::string::npos && colon != 0)
			{
				const auto end = target.data() + target.size();
				const auto parsed = std::from_chars(target.data() + colon + 1, end, line);
				if (parsed.ec == std::errc{} && parsed.ptr == end && line != 0)
				{
					const auto path = absolute_source(std::string_view(target).substr(0, colon));
					if (locations.contains_line(line, [&](auto name) { return source_path(name) == path; }))
					{
						_source_breaks[path].insert(line);
						std::cerr << "Breakpoint set at " << target << '\n';
						return;
					}
					std::cerr << "No executable source location at " << target << '\n';
					return;
				}
			}
			std::cerr << "Use break FILE:LINE or break FUNCTION with a known function name.\n";
		}

		debug_symbols _initial_locations;
		std::vector<std::string_view> _functions;
		std::optional<debug_symbols> _replacement_locations;
		std::shared_ptr<const x::module> _replacement;
		std::map<std::string, std::filesystem::path, std::less<>> _paths;
		std::map<std::filesystem::path, std::set<std::uint32_t>> _source_breaks;
		std::set<std::string, std::less<>> _function_breaks;
		std::map<std::uint64_t, position> _previous;
		position _step_from{};
		mode _mode = mode::instruction;
		debug_channel _channel;
		bool _machine;
		bool _started;
		bool _pause = false;
		bool _instruction_step = false;
		unsigned _instructions = 0;
		std::uint32_t _next_variable_reference = 0;
	};

	class program_input
	{
	public:
		explicit program_input(bool machine) : _original(machine ? std::cin.rdbuf(_empty.rdbuf()) : nullptr) {}
		~program_input()
		{
			if (_original) std::cin.rdbuf(_original);
		}

	private:
		std::istringstream _empty;
		std::streambuf *_original;
	};
}

std::int32_t debug_module(const x::module &module, const std::filesystem::path &directory, bool machine)
{
	const program_input input(machine);
	debugger session(module, machine);
	return x::debug_execution(module, std::cout, [&](const auto &state) { return session.observe(state); }, directory);
}
