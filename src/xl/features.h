#pragma once

#include "navigation.h"

namespace xl
{
	std::string document_symbols(const document &doc, std::string_view uri, bool hierarchical);
	std::string hover(workspace &project, const document &doc, std::string_view uri, std::size_t offset);
	std::string completion(workspace &project, const document &doc, std::string_view uri, std::size_t offset);
	std::string signature_help(workspace &project, const document &doc, std::string_view uri, std::size_t offset);
	std::string folding_ranges(const document &doc, bool line_only, std::size_t limit);
	std::string selection_ranges(const document &doc, const std::vector<std::size_t> &offsets);
	std::string document_links(workspace &project, const document &doc, std::string_view uri);
	std::string semantic_tokens(workspace &project, const document &doc, std::string_view uri, span extent);
	std::string inlay_hints(workspace &project, const document &doc, std::string_view uri, span extent);
	std::string format_document(const document &doc, std::string_view uri, std::string_view indentation,
		std::optional<span> selection = {});
}
