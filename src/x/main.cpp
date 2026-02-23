#include <CLI/CLI.hpp>
#include "common/global.h"

void version(CLI::App *app)
{
	auto cmd = app->add_subcommand("version", "Show version information");
	cmd->callback([&]()
				  { std::cout << "x language version: " << x::version << std::endl; });
}

void build(CLI::App *app)
{
	auto cmd = app->add_subcommand("build", "Build the project");
	cmd->callback([&]()
				  {
					  // Build logic here
				  });
}

void clean(CLI::App *app)
{
	auto cmd = app->add_subcommand("clean", "Clean the build artifacts");
	cmd->callback([&]()
				  {
					  // Clean logic here
				  });
}

void get(CLI::App *app)
{
	auto cmd = app->add_subcommand("get", "Get dependencies");
	cmd->callback([&]()
				  {
					  // Get logic here
				  });
}

void install(CLI::App *app)
{
	auto cmd = app->add_subcommand("install", "Install the project");
	cmd->callback([&]()
				  {
					  // Install logic here
				  });
}

void run(CLI::App *app)
{
	auto cmd = app->add_subcommand("run", "Run the project");
	std::vector<std::string> files;
	cmd->add_option("files", files)
		->required()
		->expected(-1);
	cmd->callback([&]()
				  {
					  // Run logic here
				  });
}

void debug(CLI::App *app)
{
	auto cmd = app->add_subcommand("debug", "Debug the project");
	std::vector<std::string> files;
	cmd->add_option("files", files)
		->required()
		->expected(-1);
	cmd->callback([&]()
				  {
					  // Debug logic here
				  });
}

int main(int argc, char **argv)
{
	CLI::App app{"x language"};

	version(&app);
	build(&app);
	clean(&app);
	get(&app);
	install(&app);
	run(&app);

	try
	{
		app.parse(argc, app.ensure_utf8(argv));
	}
	catch (const CLI::ParseError &e)
	{
		return app.exit(e);
	}

	return 0;
}