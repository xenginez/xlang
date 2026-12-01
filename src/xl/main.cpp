#include "common/tool_json.h"
#include "navigation.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cstdio>
#include <format>
#include <iostream>
#include <optional>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "frontend/parser.h"
#include "frontend/scanner.h"

namespace
{
	using x::json;
	using x::quote_json;
	constexpr std::size_t message_limit = 16 * 1024 * 1024;

	std::optional<std::string> read_message()
	{
		std::size_t length = 0;
		bool have_length = false;
		std::size_t header_size = 0;
		std::string header;
		while (std::getline(std::cin, header))
		{
			header_size += header.size() + 1;
			if (header_size > 8192)
				throw std::runtime_error("LSP header is too large");
			if (header.ends_with('\r'))
				header.pop_back();
			if (header.empty())
				break;

			const auto split = header.find(':');
			if (split == std::string::npos)
				throw std::runtime_error("invalid LSP header");
			auto field = header.substr(0, split);
			std::ranges::transform(field, field.begin(), [](unsigned char ch) { return std::tolower(ch); });
			if (field != "content-length")
				continue;
			const auto start = header.find_first_not_of(" \t", split + 1);
			const auto end = header.find_last_not_of(" \t");
			if (have_length || start == std::string::npos)
				throw std::runtime_error("invalid LSP Content-Length");
			const auto result = std::from_chars(header.data() + start, header.data() + end + 1, length);
			if (result.ec != std::errc{} || result.ptr != header.data() + end + 1 || length > message_limit)
				throw std::runtime_error("invalid LSP Content-Length");
			have_length = true;
		}
		if (header_size == 0 && std::cin.eof())
			return {};
		if (!have_length || !std::cin)
			throw std::runtime_error("missing LSP message header");
		std::string body(length, '\0');
		if (!std::cin.read(body.data(), static_cast<std::streamsize>(length)))
			throw std::runtime_error("truncated LSP message");
		return body;
	}

	void send(std::string_view body)
	{
		std::cout << "Content-Length: " << body.size() << "\r\n\r\n" << body << std::flush;
		if (!std::cout)
			throw std::runtime_error("unable to send LSP message");
	}

	void reply(std::string_view id, std::string_view result)
	{
		send(std::format(R"({{"jsonrpc":"2.0","id":{},"result":{}}})", id, result));
	}

	void error(std::string_view id, int code, std::string_view message)
	{
		send(std::format(R"({{"jsonrpc":"2.0","id":{},"error":{{"code":{},"message":{}}}}})",
			id, code, quote_json(message)));
	}

	const json &required(const json &value, std::string_view field)
	{
		if (const auto *item = value.find(field))
			return *item;
		throw x::json_error("missing field " + std::string(field));
	}

	std::int64_t version(const json &value)
	{
		if (const auto *number = std::get_if<json::number>(&value.value))
		{
			std::int64_t result;
			const auto &text = number->spelling;
			const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
			if (parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size())
				return result;
		}
		throw x::json_error("invalid document version");
	}

	std::optional<std::string> request_id(const json *item)
	{
		if (item)
		{
			if (const auto *text = std::get_if<std::string>(&item->value))
				return quote_json(*text);
			if (const auto *number = std::get_if<json::number>(&item->value))
				if (number->spelling.find_first_of(".eE") == std::string::npos)
					return number->spelling;
			throw x::json_error("invalid request ID");
		}
		return {};
	}

	class diagnostics
	{
	public:
		explicit diagnostics(std::string_view source) : _source(source) {}
		std::string check(std::string_view uri)
		{
			auto tokens = x::scanner().tokens(uri, _source.view());
			bool scanned = true;
			for (const auto &token : tokens)
				if (token.is(x::token_t::unknown))
				{
					add(token, "scan", token.value());
					scanned = false;
				}
			if (scanned)
			{
				std::erase_if(tokens, [](const x::token &token) { return token.is_comment(); });
				x::parser parser([this](const x::token &token, std::string_view message) {
					add(token, "parse", message);
				});
				parser.parse(tokens);
			}
			return "[" + _result + "]";
		}

	private:
		void add(const x::token &token, std::string_view stage, std::string_view message)
		{
			if (_count == 100)
				return;
			const auto line = std::clamp<std::size_t>(token.line(), 1, _source.lines()) - 1;
			const auto column = _source.utf16_column(line, token.column());
			const auto length = _source.scalar_width(line, token.column());
			if (_count++ != 0)
				_result += ',';
			_result += std::format(R"({{"range":{{"start":{{"line":{},"character":{}}},"end":{{"line":{},"character":{}}}}},"severity":1,"source":"xl","code":{},"message":{}}})",
				line, column, line, column + length, quote_json(stage), quote_json(message));
		}

		xl::source_text _source;
		std::string _result;
		unsigned _count = 0;
	};

	void publish(std::string_view uri, std::int64_t version, std::string_view items)
	{
		send(std::format(R"({{"jsonrpc":"2.0","method":"textDocument/publishDiagnostics","params":{{"uri":{},"version":{},"diagnostics":{}}}}})",
			quote_json(uri), version, items));
	}

	class server
	{
	public:
		int run()
		{
			while (const auto message = read_message())
			{
				try
				{
					const auto request = x::parse_json(*message);
					if (const auto result = handle(request))
						return *result;
				}
				catch (const x::json_error &problem)
				{
					error("null", -32700, problem.what());
				}
			}
			return _shutdown ? 0 : 1;
		}

	private:
		std::optional<int> handle(const json &request)
		{
			std::optional<std::string> id;
			const std::string *method;
			try
			{
				id = request_id(request.find("id"));
				if (required(request, "jsonrpc").string() != "2.0")
					throw x::json_error("expected JSON-RPC 2.0");
				method = &required(request, "method").string();
			}
			catch (const x::json_error &problem)
			{
				error(id.value_or("null"), -32600, problem.what());
				return {};
			}

			if (*method == "exit" && !id)
				return _shutdown ? 0 : 1;
			if (_shutdown)
			{
				if (id) error(*id, -32600, "server has shut down");
				return {};
			}
			if (*method == "initialize" && id && !_initialized)
			{
				reply(*id, R"({"capabilities":{"positionEncoding":"utf-16","definitionProvider":true,"textDocumentSync":{"openClose":true,"change":1}},"serverInfo":{"name":"xl"}})");
				_initialized = true;
				return {};
			}
			if (!_initialized)
			{
				if (id) error(*id, -32002, "server has not been initialized");
				return {};
			}
			if (id)
			{
				if (*method == "shutdown")
				{
					reply(*id, "null");
					_shutdown = true;
				}
				else if (*method == "textDocument/definition")
				{
					try
					{
						const auto &params = required(request, "params");
						const auto &uri = required(required(params, "textDocument"), "uri").string();
						const auto &position = required(params, "position");
						const auto line = version(required(position, "line"));
						const auto character = version(required(position, "character"));
						if (line < 0 || character < 0)
							throw x::json_error("invalid definition position");
						reply(*id, xl::find_definition(_documents, uri, static_cast<std::size_t>(line), static_cast<std::size_t>(character)));
					}
					catch (const x::json_error &problem)
					{
						error(*id, -32602, problem.what());
					}
				}
				else if (*method == "initialize")
					error(*id, -32600, "server is already initialized");
				else
					error(*id, -32601, "method not found");
				return {};
			}

			try
			{
				if (*method == "textDocument/didOpen" || *method == "textDocument/didChange" || *method == "textDocument/didClose")
					document(*method, required(request, "params"));
			}
			catch (const x::json_error &problem)
			{
				std::cerr << "xl: " << problem.what() << '\n';
			}
			return {};
		}

		void document(std::string_view method, const json &params)
		{
			const auto &doc = required(params, "textDocument");
			const auto &uri = required(doc, "uri").string();
			if (method == "textDocument/didOpen")
			{
				const auto revision = version(required(doc, "version"));
				const auto &text = required(doc, "text").string();
				publish(uri, revision, diagnostics(text).check(uri));
				_documents[uri] = {revision, text};
				return;
			}

			const auto found = _documents.find(uri);
			if (found == _documents.end())
				return;
			if (method == "textDocument/didClose")
			{
				publish(uri, found->second.version, "[]");
				_documents.erase(found);
				return;
			}
			const auto revision = version(required(doc, "version"));
			if (revision <= found->second.version)
				return;
			const auto &changes = required(params, "contentChanges").items();
			if (changes.empty())
				return;
			const auto &change = changes.back();
			if (change.find("range"))
				throw x::json_error("expected a full document update");
			const auto &text = required(change, "text").string();
			publish(uri, revision, diagnostics(text).check(uri));
			found->second = {revision, text};
		}

		xl::open_documents _documents;
		bool _initialized = false;
		bool _shutdown = false;
	};
}

int main(int argc, char **argv)
{
	if (argc == 2 && std::string_view(argv[1]) == "--version")
	{
		std::cout << x::version << '\n';
		return 0;
	}
	if (argc != 1 && (argc != 2 || std::string_view(argv[1]) != "--stdio"))
	{
		std::cerr << "usage: xl [--stdio | --version]\n";
		return 1;
	}
#ifdef _WIN32
	if (_setmode(_fileno(stdin), _O_BINARY) == -1 || _setmode(_fileno(stdout), _O_BINARY) == -1)
	{
		std::cerr << "xl: unable to configure binary standard I/O\n";
		return 1;
	}
#endif
	try
	{
		return server().run();
	}
	catch (const std::exception &problem)
	{
		std::cerr << "xl: " << problem.what() << '\n';
		return 1;
	}
}
