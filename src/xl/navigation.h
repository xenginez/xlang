#pragma once

#include "document.h"

#include <filesystem>
#include <set>

namespace xl
{
	std::optional<std::filesystem::path> file_path(std::string_view uri);
	std::string file_uri(const std::filesystem::path &path);
	std::string path_name(const std::filesystem::path &path);

	struct site
	{
		std::string path;
		std::size_t line;
		std::size_t column;
		auto operator<=>(const site &) const = default;
	};

	struct target
	{
		site declaration;
		std::string name;
		std::string detail;
		std::vector<std::string> parameters;
		bool function;
		bool local = false;
		bool nominal = false;
		bool parameter = false;
		std::optional<site> type_definition;
		std::string type_name;
	};

	struct analysis
	{
		std::map<site, std::optional<target>> references;
		std::map<std::string, std::filesystem::path, std::less<>> imports;
		std::set<std::filesystem::path> dependencies;
		std::vector<diagnostic> diagnostics;
		bool complete = false;
	};

	struct document_view
	{
		std::string uri;
		std::shared_ptr<const document> doc;
	};

	class workspace
	{
	public:
		bool store(std::string_view uri, std::int64_t version, std::string text);
		bool close(std::string_view uri);
		void save(std::string_view uri);
		void disk_changed(std::string_view uri, bool membership_changed);
		void invalidate();
		std::shared_ptr<const document> get(std::string_view uri);
		std::optional<document_view> from_path(std::string_view path);
		std::string identity(std::string_view uri) const;
		const analysis &analyze(std::string_view uri);
		std::optional<target> resolve(std::string_view uri, const document &doc, std::size_t offset);
		std::string definition(std::string_view uri, const document &doc, std::size_t offset, bool type_definition = false);
		std::string references(std::string_view uri, const document &doc, std::size_t offset, bool include_declaration, bool highlights);
		std::string rename(std::string_view uri, const document &doc, std::size_t offset, const std::optional<std::string> &name);
		std::string diagnostics(std::string_view uri);
		std::string symbols(std::string_view query);

		const open_documents &opened() const { return _opened; }
		std::map<std::string, std::filesystem::path, std::less<>> folders;

	private:
		struct source_index
		{
			std::set<std::string, std::less<>> identifiers;
			bool imports = false;
		};

		struct reference_search
		{
			std::set<site> sites;
			bool complete = true;
		};

		analysis inspect(std::string_view uri);
		std::vector<std::string> project_sources();
		const source_index &index(std::string_view uri);
		reference_search find_references(std::string_view uri, const target &value, const std::vector<std::string> &project);
		std::string rename_project(std::string_view uri, const document &doc, std::size_t offset,
			const target &value, const std::optional<std::string> &name);
		bool invalidate_document(std::string_view uri, const std::optional<std::filesystem::path> &path);
		std::optional<std::filesystem::path> _path(std::string_view uri) const;
		std::shared_ptr<const document> read(const std::filesystem::path &path);
		open_documents _opened;
		std::map<std::string, std::filesystem::path, std::less<>> _paths;
		std::map<std::filesystem::path, std::string> _uris;
		std::map<std::filesystem::path, std::shared_ptr<const document>> _disk;
		std::map<std::string, analysis, std::less<>> _analyses;
		std::optional<std::set<std::filesystem::path>> _project_paths;
		std::map<std::string, source_index, std::less<>> _source_index;
	};

	const symbol *declared_symbol(const std::vector<symbol> &symbols, std::size_t offset);
}
