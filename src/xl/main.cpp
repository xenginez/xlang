#include "common/digest.h"
#include "common/module_file.h"
#include "common/tool_json.h"
#include "features.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <cstdio>
#include <format>
#include <iostream>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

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
		for (int ch; (ch = std::cin.get()) != std::char_traits<char>::eof();)
		{
			if (++header_size > 8192)
				throw std::runtime_error("LSP header is too large");
			if (ch != '\n')
			{
				header += static_cast<char>(ch);
				continue;
			}
			if (header.ends_with('\r'))
				header.pop_back();
			if (header.empty())
				break;

			const auto split = header.find(':');
			if (split == std::string::npos)
				throw std::runtime_error("invalid LSP header");
			auto field = header.substr(0, split);
			std::ranges::transform(field, field.begin(), [](unsigned char ch) { return std::tolower(ch); });
			if (field == "content-length")
			{
				const auto start = header.find_first_not_of(" \t", split + 1);
				const auto end = header.find_last_not_of(" \t");
				if (have_length || start == std::string::npos)
					throw std::runtime_error("invalid LSP Content-Length");
				const auto result = std::from_chars(header.data() + start, header.data() + end + 1, length);
				if (result.ec != std::errc{} || result.ptr != header.data() + end + 1 || length > message_limit)
					throw std::runtime_error("invalid LSP Content-Length");
				have_length = true;
			}
			header.clear();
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

	const json *member(const json *object, std::string_view field)
	{
		return object ? object->find(field) : nullptr;
	}

	bool boolean(const json &value)
	{
		if (const auto *found = std::get_if<bool>(&value.value))
			return *found;
		throw x::json_error("expected a boolean");
	}

	bool option(const json *object, std::string_view field)
	{
		const auto *value = member(object, field);
		return value && boolean(*value);
	}

	std::int64_t integer(const json &value)
	{
		if (const auto *number = std::get_if<json::number>(&value.value))
		{
			std::int64_t result;
			const auto &text = number->spelling;
			const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
			if (parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size())
				return result;
		}
		throw x::json_error("expected an integer");
	}

	std::size_t unsigned_integer(const json &value)
	{
		const auto parsed = integer(value);
		if (parsed < 0 || parsed > INT32_MAX)
			throw x::json_error("unsigned integer out of range");
		return static_cast<std::size_t>(parsed);
	}

	xl::position position(const json &value)
	{
		return {unsigned_integer(required(value, "line")), unsigned_integer(required(value, "character"))};
	}

	std::optional<xl::span> range(const xl::source_text &source, const json &value)
	{
		const auto start = source.offset(position(required(value, "start")));
		const auto end = source.offset(position(required(value, "end")));
		if (!start || !end || *end < *start)
			return {};
		return xl::span{*start, *end};
	}

	std::optional<std::string> request_id(const json *item)
	{
		if (!item)
			return {};
		if (const auto *text = std::get_if<std::string>(&item->value))
			return quote_json(*text);
		if (const auto *number = std::get_if<json::number>(&item->value))
			if (number->spelling.find_first_of(".eE") == std::string::npos)
				return number->spelling;
		throw x::json_error("invalid request ID");
	}

	void publish(std::string_view uri, std::string_view items, std::optional<std::int64_t> revision)
	{
		const auto version = revision ? std::format(",\"version\":{}", *revision) : std::string{};
		send(std::format(R"({{"jsonrpc":"2.0","method":"textDocument/publishDiagnostics","params":{{"uri":{},"diagnostics":{}{}}}}})",
			quote_json(uri), items, version));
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
					const auto envelope = x::parse_json(*message);
					if (const auto result = handle(envelope))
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
		std::optional<int> handle(const json &envelope)
		{
			std::optional<std::string> id;
			std::string_view method;
			try
			{
				if (required(envelope, "jsonrpc").string() != "2.0")
					throw x::json_error("expected JSON-RPC 2.0");
				id = request_id(envelope.find("id"));
				if (!envelope.find("method") && id && (envelope.find("result") || envelope.find("error")))
				{
					if (_refresh_id == *id)
					{
						_refresh_id.clear();
						if (_refresh_pending && !_shutdown && !envelope.find("error"))
							refresh_pull();
					}
					return {};
				}
				method = required(envelope, "method").string();
			}
			catch (const x::json_error &problem)
			{
				error(id.value_or("null"), -32600, problem.what());
				return {};
			}
			if (method == "exit" && !id)
				return _shutdown ? 0 : 1;
			if (_shutdown)
			{
				if (id) error(*id, -32600, "server has shut down");
				return {};
			}
			try
			{
				if (id && method == "initialize")
				{
					if (_initialized)
						error(*id, -32600, "server is already initialized");
					else
						initialize(*id, required(envelope, "params"));
				}
				else if (!_initialized)
				{
					if (id) error(*id, -32002, "server has not been initialized");
				}
				else if (id && method == "shutdown")
				{
					reply(*id, "null");
					_shutdown = true;
				}
				else if (id)
				{
					if (const auto result = request(method, envelope.find("params")))
						reply(*id, *result);
					else
						error(*id, -32601, "method not found");
				}
				else
					notification(method, envelope.find("params"));
			}
			catch (const x::json_error &problem)
			{
				if (id) error(*id, -32602, problem.what());
				else std::cerr << "xl: " << problem.what() << '\n';
			}
			catch (const std::exception &problem)
			{
				if (id) error(*id, -32603, problem.what());
				else std::cerr << "xl: " << problem.what() << '\n';
			}
			return {};
		}

		void add_folder(std::string_view uri)
		{
			if (const auto path = xl::file_path(uri))
				_workspace.folders.insert_or_assign(std::string(uri), *path);
		}

		void initialize(std::string_view id, const json &params)
		{
			const auto &capabilities = required(params, "capabilities");
			if (!std::holds_alternative<json::object>(capabilities.value))
				throw x::json_error("expected client capabilities object");
			const auto *text = capabilities.find("textDocument");
			const auto *workspace = capabilities.find("workspace");
			_pull_diagnostics = member(text, "diagnostic") && option(member(workspace, "diagnostics"), "refreshSupport");
			_hierarchical = option(member(text, "documentSymbol"), "hierarchicalDocumentSymbolSupport");
			const auto *folding = member(text, "foldingRange");
			_line_only_folding = option(folding, "lineFoldingOnly");
			if (const auto *limit = member(folding, "rangeLimit"))
				_folding_limit = unsigned_integer(*limit);
			if (const auto *folders = params.find("workspaceFolders"); folders && !std::holds_alternative<std::nullptr_t>(folders->value))
				for (const auto &folder : folders->items())
					add_folder(required(folder, "uri").string());
			else if (const auto *uri = params.find("rootUri"); uri && !std::holds_alternative<std::nullptr_t>(uri->value))
				add_folder(uri->string());
			else if (const auto *path = params.find("rootPath"); path && !std::holds_alternative<std::nullptr_t>(path->value))
			{
				const auto root = std::filesystem::weakly_canonical(x::utf8_path(path->string()));
				if (root.is_absolute())
					add_folder(xl::file_uri(root));
			}
			std::string result = R"({"capabilities":{
				"positionEncoding":"utf-16",
				"textDocumentSync":{"openClose":true,"change":2,"save":{"includeText":false}},
				"definitionProvider":true,"typeDefinitionProvider":true,"hoverProvider":true,"referencesProvider":true,"documentHighlightProvider":true,
				"renameProvider":{"prepareProvider":true},"inlayHintProvider":true,
				"completionProvider":{"triggerCharacters":["."]},"signatureHelpProvider":{"triggerCharacters":["(",","],"retriggerCharacters":[","]},
				"documentSymbolProvider":true,"workspaceSymbolProvider":true,"foldingRangeProvider":true,"selectionRangeProvider":true,
				"documentLinkProvider":{},"documentFormattingProvider":true,"documentRangeFormattingProvider":true,
				"semanticTokensProvider":{"legend":{"tokenTypes":["namespace","type","class","enum","interface","struct","typeParameter","parameter","variable","property","enumMember","function","method","keyword","comment","string","number","operator"],"tokenModifiers":["declaration","readonly"]},"range":true,"full":true},
				"workspace":{"workspaceFolders":{"supported":true,"changeNotifications":true}})";
			if (_pull_diagnostics)
				result += R"(,"diagnosticProvider":{"identifier":"xl","interFileDependencies":true,"workspaceDiagnostics":false})";
			result += R"(},"serverInfo":{"name":"xl"}})";
			reply(id, result);
			_initialized = true;
		}

		std::optional<std::string> request(std::string_view method, const json *params)
		{
			if (method == "workspace/symbol")
			{
				if (!params) throw x::json_error("missing params");
				return _workspace.symbols(required(*params, "query").string());
			}
			constexpr std::array document_methods = {
				"definition", "hover", "references", "documentHighlight", "completion", "signatureHelp", "documentSymbol",
				"foldingRange", "selectionRange", "documentLink", "formatting", "rangeFormatting", "semanticTokens/full", "semanticTokens/range",
				"typeDefinition", "prepareRename", "rename", "diagnostic", "inlayHint"
			};
			if (!method.starts_with("textDocument/") || std::ranges::find(document_methods, method.substr(13)) == document_methods.end())
				return {};
			if (!params)
				throw x::json_error("missing params");
			method.remove_prefix(13);
			const auto &uri = required(required(*params, "textDocument"), "uri").string();
			if (method == "diagnostic")
			{
				const auto items = _workspace.diagnostics(uri);
				const auto result_id = x::sha256(std::as_bytes(std::span(items)));
				if (const auto *previous = params->find("previousResultId"); previous && previous->string() == result_id)
					return std::format(R"({{"kind":"unchanged","resultId":{}}})", quote_json(result_id));
				return std::format(R"({{"kind":"full","resultId":{},"items":{}}})", quote_json(result_id), items);
			}
			const auto doc = _workspace.get(uri);
			if (method == "documentSymbol")
				return doc ? xl::document_symbols(*doc, uri, _hierarchical) : "[]";
			if (method == "foldingRange")
				return doc ? xl::folding_ranges(*doc, _line_only_folding, _folding_limit) : "[]";
			if (method == "documentLink")
				return doc ? xl::document_links(_workspace, *doc, uri) : "[]";
			if (method == "selectionRange")
			{
				std::vector<std::size_t> offsets;
				for (const auto &item : required(*params, "positions").items())
				{
					const auto value = position(item);
					if (!doc) continue;
					const auto offset = doc->source.offset(value);
					if (!offset) throw x::json_error("invalid selection position");
					offsets.push_back(*offset);
				}
				return doc ? xl::selection_ranges(*doc, offsets) : "null";
			}
			if (method == "formatting" || method == "rangeFormatting")
			{
				const auto &options = required(*params, "options");
				const auto spaces = boolean(required(options, "insertSpaces"));
				const auto width = unsigned_integer(required(options, "tabSize"));
				if (width == 0 || width > 256) throw x::json_error("tabSize must be between 1 and 256");
				if (!doc) return "[]";
				std::optional<xl::span> selection;
				if (method == "rangeFormatting")
				{
					selection = range(doc->source, required(*params, "range"));
					if (!selection) throw x::json_error("invalid formatting range");
				}
				return xl::format_document(*doc, uri, spaces ? std::string(width, ' ') : "\t", selection);
			}
			if (method == "semanticTokens/full" || method == "semanticTokens/range")
			{
				if (!doc) return "null";
				const auto extent = method == "semanticTokens/full" ? std::optional(xl::span{0, doc->source.text().size()}) :
					range(doc->source, required(*params, "range"));
				if (!extent) throw x::json_error("invalid semantic token range");
				return xl::semantic_tokens(_workspace, *doc, uri, *extent);
			}
			if (method == "inlayHint")
			{
				if (!doc) return "[]";
				const auto extent = range(doc->source, required(*params, "range"));
				if (!extent) throw x::json_error("invalid inlay hint range");
				return xl::inlay_hints(_workspace, *doc, uri, *extent);
			}
			const auto value = position(required(*params, "position"));
			const auto offset = doc ? doc->source.offset(value) : std::nullopt;
			if (method == "references")
			{
				const auto declaration = boolean(required(required(*params, "context"), "includeDeclaration"));
				return offset ? _workspace.references(uri, *doc, *offset, declaration, false) : "[]";
			}
			if (!offset) return "null";
			if (method == "definition") return _workspace.definition(uri, *doc, *offset);
			if (method == "typeDefinition") return _workspace.definition(uri, *doc, *offset, true);
			if (method == "prepareRename") return _workspace.rename(uri, *doc, *offset, {});
			if (method == "rename") return _workspace.rename(uri, *doc, *offset, required(*params, "newName").string());
			if (method == "hover") return xl::hover(_workspace, *doc, uri, *offset);
			if (method == "documentHighlight") return _workspace.references(uri, *doc, *offset, true, true);
			if (method == "completion") return xl::completion(_workspace, *doc, uri, *offset);
			return xl::signature_help(_workspace, *doc, uri, *offset);
		}

		void notification(std::string_view method, const json *params)
		{
			if (method == "workspace/didChangeWatchedFiles")
			{
				if (!params) throw x::json_error("missing params");
				std::vector<std::pair<std::string_view, bool>> changes;
				for (const auto &change : required(*params, "changes").items())
				{
					const auto type = unsigned_integer(required(change, "type"));
					if (type < 1 || type > 3) throw x::json_error("invalid watched file change type");
					changes.emplace_back(required(change, "uri").string(), type != 2);
				}
				for (const auto &[uri, membership_changed] : changes)
					_workspace.disk_changed(uri, membership_changed);
				if (!changes.empty()) refresh({}, true);
				return;
			}
			if (method == "workspace/didChangeConfiguration")
			{
				_workspace.invalidate();
				refresh({}, true);
				return;
			}
			if (method == "workspace/didChangeWorkspaceFolders" && params)
			{
				const auto &event = required(*params, "event");
				for (const auto &folder : required(event, "removed").items())
					_workspace.folders.erase(required(folder, "uri").string());
				for (const auto &folder : required(event, "added").items())
					add_folder(required(folder, "uri").string());
				_workspace.invalidate();
				refresh({}, true);
				return;
			}
			if (method != "textDocument/didOpen" && method != "textDocument/didChange" && method != "textDocument/didClose" && method != "textDocument/didSave")
				return;
			if (!params) throw x::json_error("missing params");
			const auto &identifier = required(*params, "textDocument");
			const auto &uri = required(identifier, "uri").string();
			const auto &open = _workspace.opened();
			const auto found = open.find(uri);
			if (method == "textDocument/didOpen")
			{
				if (found != open.end()) return;
				const auto dependent = _workspace.store(uri, integer(required(identifier, "version")), required(identifier, "text").string());
				refresh(uri, dependent);
			}
			else if (found != open.end())
			{
				if (method == "textDocument/didClose")
				{
					if (!_pull_diagnostics) publish(uri, "[]", found->second->version);
					_published.erase(uri);
					const auto dependent = _workspace.close(uri);
					refresh({}, dependent);
				}
				else if (method == "textDocument/didSave")
				{
					_workspace.save(uri);
					refresh({}, true);
				}
				else
					change(uri, *found->second, integer(required(identifier, "version")), required(*params, "contentChanges").items());
			}
		}

		void change(std::string_view uri, const xl::document &doc, std::int64_t version, const json::array &changes)
		{
			if (version <= doc.version || changes.empty())
				return;
			std::string updated = doc.source.text();
			for (const auto &change : changes)
			{
				const auto &text = required(change, "text").string();
				if (const auto *edit = change.find("range"))
				{
					const xl::source_text source(updated);
					const auto extent = range(source, *edit);
					if (!extent) throw x::json_error("invalid incremental edit range");
					if (const auto *length = change.find("rangeLength"); length && unsigned_integer(*length) != xl::source_text::utf16_length(source.slice(*extent)))
						throw x::json_error("incremental edit rangeLength does not match range");
					updated.replace(extent->begin, extent->end - extent->begin, text);
				}
				else
					updated = text;
				if (updated.size() > message_limit) throw x::json_error("document exceeds 16 MiB");
			}
			const auto dependent = _workspace.store(uri, version, std::move(updated));
			refresh(uri, dependent);
		}

		void refresh_pull()
		{
			if (!_refresh_id.empty())
			{
				_refresh_pending = true;
				return;
			}
			_refresh_pending = false;
			_refresh_id = quote_json(std::format("xl-diagnostics-{}", ++_refresh_sequence));
			send(std::format(R"({{"jsonrpc":"2.0","id":{},"method":"workspace/diagnostic/refresh"}})", _refresh_id));
		}

		void refresh(std::string_view changed, bool dependent)
		{
			if (_pull_diagnostics)
			{
				if (dependent) refresh_pull();
				return;
			}
			const auto update = [&](const std::string &uri, const xl::document &doc) {
				auto diagnostics = _workspace.diagnostics(uri);
				const auto found = _published.find(uri);
				if (uri == changed || found == _published.end() || found->second != diagnostics)
				{
					publish(uri, diagnostics, doc.version);
					_published.insert_or_assign(uri, std::move(diagnostics));
				}
			};
			const auto &opened = _workspace.opened();
			if (const auto found = opened.find(changed); found != opened.end())
				update(found->first, *found->second);
			for (const auto &[uri, doc] : opened)
				if (uri != changed)
					update(uri, *doc);
		}

		xl::workspace _workspace;
		std::map<std::string, std::string, std::less<>> _published;
		std::string _refresh_id;
		std::size_t _refresh_sequence = 0;
		std::size_t _folding_limit = 5000;
		bool _hierarchical = false;
		bool _line_only_folding = false;
		bool _pull_diagnostics = false;
		bool _refresh_pending = false;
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
	std::ios::sync_with_stdio(false);
	std::cin.tie(nullptr);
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
