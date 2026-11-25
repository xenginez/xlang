#include "template_source.h"

#include <iomanip>
#include <sstream>
#include <stdexcept>

#include "ast_node.h"
#include "source_module.h"

namespace
{
	using namespace x;
	constexpr auto template_section = "library_templates";

	class template_source
	{
	public:
		explicit template_source(std::span<const std::byte> bytes)
			: _text(bytes.empty() ? "" : reinterpret_cast<const char *>(bytes.data()), bytes.size())
		{
			if (_text.starts_with("\xEF\xBB\xBF"))
				_text.remove_prefix(3);
			for (std::size_t offset = 0; offset < _text.size(); ++offset)
				if (_text[offset] == '\n')
					_lines.push_back(offset + 1);
		}

		void append(std::span<const std::shared_ptr<ast_node>> nodes, std::string &result)
		{
			for (const auto &node : nodes)
			{
				if (const auto *generic = dynamic_cast<const template_declaration *>(node.get()))
				{
					const auto &source = generic->source;
					const auto begin = offset(source.first_line, source.first_column);
					const auto end = offset(source.last_line, source.last_column) + 1;
					result.append(_text.substr(begin, end - begin));
					result += '\n';
					_has_exports |= generic->access_modifier == access_modifier_t::public_;
				}
				else if (const auto *space = dynamic_cast<const namespace_declaration *>(node.get()))
				{
					std::string members;
					append(space->members, members);
					if (!members.empty())
						result += "namespace " + space->name + " {\n" + members + "}\n";
				}
			}
		}

		bool has_exports() const { return _has_exports; }

	private:
		std::size_t offset(std::size_t line, std::size_t column) const
		{
			auto result = _lines.at(line - 1);
			for (; column > 1 && result < _text.size(); --column)
			{
				++result;
				while (result < _text.size() && (static_cast<unsigned char>(_text[result]) & 0xc0) == 0x80)
					++result;
			}
			return result;
		}

		std::string_view _text;
		std::vector<std::size_t> _lines{0};
		bool _has_exports = false;
	};

	void validate_nodes(std::span<const std::shared_ptr<ast_node>> nodes, bool imports)
	{
		for (const auto &node : nodes)
			if (const auto *space = dynamic_cast<const namespace_declaration *>(node.get()))
				validate_nodes(space->members, false);
			else if (const auto *dependency = dynamic_cast<const import_node *>(node.get()); dependency && imports)
			{
				if ((dependency->import_type != import_t::source_ || !dependency->source.starts_with("std.")) &&
					dependency->import_type != import_t::module_)
					throw std::runtime_error("invalid library template dependency metadata");
			}
			else if (node->ast_type() != astnode_t::template_declaration)
				throw std::runtime_error("invalid library template declaration metadata");
	}
}

std::string x::export_template_source(const source_module &source, std::span<const std::byte> bytes)
{
	std::string body;
	template_source templates(bytes);
	templates.append(source.program->nodes, body);
	if (!templates.has_exports())
		return {};

	std::ostringstream imports;
	for (const auto &node : source.program->nodes)
		if (const auto *declaration = dynamic_cast<const import_node *>(node.get());
			declaration && declaration->import_type == import_t::source_ && declaration->source.starts_with("std."))
			imports << "import " << std::quoted(declaration->source) << " as " << declaration->alias << ";\n";
	for (const auto &[alias, dependency] : source.binary_libraries)
	{
		imports << "import " << std::quoted(dependency.runtime_path) << ", type=module";
		std::string version;
		for (const auto &requirement : dependency.version_requirements)
		{
			if (!version.empty())
				version += ',';
			version += requirement;
		}
		if (!version.empty())
			imports << ", version=" << std::quoted(version);
		imports << " as " << alias << ";\n";
	}
	return imports.str() + body;
}

std::string x::read_template_source(const module &artifact)
{
	std::string result;
	for (const auto &section : artifact._custom.entries)
		if (section.name == template_section)
		{
			if (!result.empty())
				throw std::runtime_error("duplicate library template metadata");
			const auto consumed = module::read_str(section.data, 0, result);
			if (result.empty() || static_cast<std::size_t>(consumed) != section.data.size())
				throw std::runtime_error("invalid library template metadata");
		}
	return result;
}

void x::write_template_source(module &artifact, const std::string &source)
{
	if (source.empty())
		return;
	auto &section = artifact._custom.entries.emplace_back(module::custom_section::entry{template_section, {}});
	module::write_str(section.data, source);
}

void x::validate_template_source(const program_node &program)
{
	validate_nodes(program.nodes, true);
}
