#include "c_header.h"

#include <stdexcept>

#ifdef XLANG_ENABLE_C_HEADERS
#include <algorithm>
#include <exception>
#include <map>
#include <memory>
#include <set>
#include <string_view>
#include <type_traits>
#include <utility>

#include <clang-c/Index.h>

#include "common/module_file.h"
#include "scanner.h"

namespace
{
	struct unsupported_declaration {};

	std::string spelling(CXString value)
	{
		const auto release = [&value](const CXString *) { clang_disposeString(value); };
		const std::unique_ptr<const CXString, decltype(release)> guard(&value, release);
		const char *text = clang_getCString(value);
		return text ? text : "";
	}

	std::string identifier(CXCursor cursor)
	{
		const auto name = spelling(clang_getCursorSpelling(cursor));
		const auto tokens = x::scanner{}.tokens("", name);
		if (tokens.empty() || tokens.front().type() != x::token_t::identifier || tokens.front().value() != name)
			throw unsupported_declaration{};
		return name;
	}

	std::vector<CXCursor> children(CXCursor cursor)
	{
		struct result { std::vector<CXCursor> cursors; std::exception_ptr failure; } collected;
		clang_visitChildren(cursor, [](CXCursor child, CXCursor, CXClientData data) {
			auto &result = *static_cast<struct result *>(data);
			try { result.cursors.push_back(child); }
			catch (...) { result.failure = std::current_exception(); return CXChildVisit_Break; }
			return CXChildVisit_Continue;
		}, &collected);
		if (collected.failure) std::rethrow_exception(collected.failure);
		return std::move(collected.cursors);
	}

	std::string integer_type(CXType type, bool is_signed)
	{
		const auto size = clang_Type_getSizeOf(type);
		if (size != 1 && size != 2 && size != 4 && size != 8) throw unsupported_declaration{};
		return std::string(is_signed ? "int" : "uint") + std::to_string(size * 8);
	}

	long long align_up(long long size, long long alignment)
	{
		return (size + alignment - 1) / alignment * alignment;
	}

	class bindings
	{
	public:
		std::string translate(CXTranslationUnit unit)
		{
			std::set<std::string> matched;
			std::string functions;
			for (const auto cursor : children(clang_getTranslationUnitCursor(unit)))
			{
				if (clang_getCursorKind(cursor) != CXCursor_FunctionDecl || clang_getCursorLinkage(cursor) != CXLinkage_External ||
					!clang_Location_isFromMainFile(clang_getCursorLocation(cursor)) || clang_isCursorDefinition(cursor)) continue;
				try
				{
					const auto name = identifier(cursor);
					if (matched.contains(name)) continue;
					const auto signature = clang_getCanonicalType(clang_getCursorType(cursor));
					const auto declaration = function(signature, name, true);
					functions += "[extern=\"__c_header_library." + name + "\"] ";
					if (clang_isFunctionTypeVariadic(signature)) functions += "[variadic] ";
					functions += "public " + declaration + ";\n";
					matched.insert(name);
				}
				catch (const unsupported_declaration &) {}
			}
			if (functions.empty()) throw std::runtime_error("C header has no supported externally linked function declarations");
			return _definitions + functions;
		}

	private:
		std::string function(CXType signature, std::string_view name, bool outermost)
		{
			const auto convention = clang_getFunctionTypeCallingConv(signature);
			const auto variadic = clang_isFunctionTypeVariadic(signature);
			if (signature.kind != CXType_FunctionProto || (variadic && !outermost) ||
				(convention != CXCallingConv_C && convention != CXCallingConv_Default)) throw unsupported_declaration{};
			std::string result = name.empty() ? "func(" : "func " + std::string(name) + "(";
			const auto count = clang_getNumArgTypes(signature);
			if (count < 0 || count > 256 || (variadic && count == 0)) throw unsupported_declaration{};
			for (int index = 0; index < count; ++index)
			{
				if (index != 0) result += ", ";
				if (!name.empty()) result += "arg" + std::to_string(index) + ": ";
				result += type(clang_getArgType(signature, index), outermost, true);
			}
			result += ')';
			const auto output = type(clang_getResultType(signature), false, outermost);
			if (output != "void") result += " -> " + output;
			return result;
		}

		std::string type(CXType input, bool allow_callback, bool allow_string)
		{
			const auto canonical = clang_getCanonicalType(input);
			switch (canonical.kind)
			{
			case CXType_Void: return "void";
			case CXType_Bool: return "bool";
			case CXType_Char_U: case CXType_UChar: case CXType_UShort: case CXType_UInt:
			case CXType_ULong: case CXType_ULongLong: return integer_type(canonical, false);
			case CXType_Char_S: case CXType_SChar: case CXType_Short: case CXType_Int:
			case CXType_Long: case CXType_LongLong: return integer_type(canonical, true);
			case CXType_Float: return "float32";
			case CXType_Double: return "float64";
			case CXType_Enum: return type(clang_getEnumDeclIntegerType(clang_getTypeDeclaration(canonical)), false, false);
			case CXType_Record: return record(canonical);
			case CXType_Pointer:
			{
				const auto pointee = clang_getPointeeType(canonical);
				if (allow_callback && pointee.kind == CXType_FunctionProto)
					return function(pointee, {}, false);
				if (allow_string && clang_isConstQualifiedType(pointee) &&
					(pointee.kind == CXType_Char_S || pointee.kind == CXType_Char_U)) return "string";
				return "cptr";
			}
			default: throw unsupported_declaration{};
			}
		}

		std::string record(CXType type_info)
		{
			const auto cursor = clang_getCursorDefinition(clang_getTypeDeclaration(type_info));
			if (clang_getCursorKind(cursor) != CXCursor_StructDecl) throw unsupported_declaration{};
			const auto name = identifier(cursor);
			if (const auto known = _records.find(name); known != _records.end())
			{
				if (!clang_equalCursors(known->second, cursor)) throw unsupported_declaration{};
				return name;
			}
			std::string declaration = "public struct " + name + " {\n";
			long long size = 0, required_alignment = 1;
			for (const auto field : children(cursor))
			{
				if (clang_getCursorKind(field) != CXCursor_FieldDecl) continue;
				if (clang_Cursor_isBitField(field)) throw unsupported_declaration{};
				const auto field_type = clang_getCursorType(field);
				const auto alignment = clang_Type_getAlignOf(field_type);
				const auto field_size = clang_Type_getSizeOf(field_type);
				const auto offset = clang_Cursor_getOffsetOfField(field);
				if (alignment <= 0 || field_size <= 0 || offset < 0 || offset % 8 != 0 || offset / 8 != align_up(size, alignment))
					throw unsupported_declaration{};
				declaration += "\t" + identifier(field) + ": " + type(field_type, false, false) + ";\n";
				size = offset / 8 + field_size;
				required_alignment = std::max(required_alignment, alignment);
			}
			if (size == 0 || clang_Type_getAlignOf(type_info) != required_alignment ||
				clang_Type_getSizeOf(type_info) != align_up(size, required_alignment)) throw unsupported_declaration{};
			_records.emplace(name, cursor);
			_definitions += declaration + "}\n";
			return name;
		}

		std::map<std::string, CXCursor> _records;
		std::string _definitions;
	};

	std::vector<std::filesystem::path> includes(CXTranslationUnit unit)
	{
		struct list
		{
			CXTranslationUnit unit;
			std::vector<std::filesystem::path> paths;
			std::exception_ptr failure;
		} result{unit};
		clang_getInclusions(unit, [](CXFile file, CXSourceLocation *, unsigned depth, CXClientData data) {
			auto &result = *static_cast<list *>(data);
			if (depth == 0 || result.failure || clang_Location_isInSystemHeader(clang_getLocation(result.unit, file, 1, 1))) return;
			try { result.paths.push_back(x::utf8_path(spelling(clang_getFileName(file)))); }
			catch (...) { result.failure = std::current_exception(); }
		}, &result);
		if (result.failure) std::rethrow_exception(result.failure);
		return std::move(result.paths);
	}
}
#endif

x::c_header_bindings x::bind_c_header(const std::filesystem::path &header, std::string_view target)
{
#ifdef XLANG_ENABLE_C_HEADERS
	const std::unique_ptr<void, decltype(&clang_disposeIndex)> index(clang_createIndex(0, 0), clang_disposeIndex);
	if (!index) throw std::runtime_error("cannot initialize C header parser");
	const auto path = header.generic_u8string();
	const auto target_option = "--target=" + std::string(target);
	const char *options[] = {"-x", "c", "-std=c17", "-fno-modules", target_option.c_str()};
	const auto parsed = clang_parseTranslationUnit(index.get(), reinterpret_cast<const char *>(path.c_str()), options,
		target.empty() ? 4 : 5,
		nullptr, 0, CXTranslationUnit_SkipFunctionBodies);
	const std::unique_ptr<std::remove_pointer_t<CXTranslationUnit>, decltype(&clang_disposeTranslationUnit)>
		unit(parsed, clang_disposeTranslationUnit);
	if (!unit) throw std::runtime_error("cannot parse C header");
	for (unsigned i = 0, count = clang_getNumDiagnostics(unit.get()); i < count; ++i)
	{
		const std::unique_ptr<void, decltype(&clang_disposeDiagnostic)> error(clang_getDiagnostic(unit.get(), i), clang_disposeDiagnostic);
		if (clang_getDiagnosticSeverity(error.get()) >= CXDiagnostic_Error)
			throw std::runtime_error(spelling(clang_formatDiagnostic(error.get(), clang_defaultDiagnosticDisplayOptions())));
	}
	return {bindings{}.translate(unit.get()), includes(unit.get())};
#else
	throw std::runtime_error("C header imports require XLANG_ENABLE_C_HEADERS");
#endif
}
