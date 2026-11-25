#include "git_dependency.h"

#include <chrono>
#include <stdexcept>
#include <vector>

#include "common/digest.h"
#include "runtime/standard_process.h"

#ifdef XLANG_GIT_EXECUTABLE
namespace
{
	using path = std::filesystem::path;

	std::string display(const path &file)
	{
		const auto text = file.generic_u8string();
		return {text.begin(), text.end()};
	}

	std::string process_text(const std::vector<std::byte> &bytes)
	{
		if (bytes.empty())
			return {};
		std::string result(reinterpret_cast<const char *>(bytes.data()), bytes.size());
		const auto last = result.find_last_not_of("\r\n");
		if (last == result.npos)
			return {};
		result.resize(last + 1);
		return result;
	}

	std::string git(const path &directory, std::initializer_list<std::string> command)
	{
		std::vector<std::string> arguments{"-C", display(directory),
			"-c", "core.hooksPath=" + display(directory / ".git/xlang-no-hooks"),
			"-c", "credential.interactive=never", "-c", "protocol.ext.allow=never"};
		arguments.insert(arguments.end(), command.begin(), command.end());
		const auto captured = x::capture_process(XLANG_GIT_EXECUTABLE, arguments, {});
		if (captured.status != 0)
			throw std::runtime_error("Git " + *command.begin() + " failed: " + process_text(captured.error));
		return process_text(captured.output);
	}

	class checkout_staging
	{
	public:
		checkout_staging(const path &parent, std::string_view key)
		{
			const auto serial = std::chrono::steady_clock::now().time_since_epoch().count();
			const auto prefix = std::string(key) + ".tmp-" + std::to_string(x::current_process_id()) + "-" + std::to_string(serial);
			for (unsigned attempt = 0; attempt < 32; ++attempt)
			{
				auto candidate = parent / (prefix + "-" + std::to_string(attempt));
				if (std::filesystem::create_directory(candidate))
				{
					_directory = std::move(candidate);
					return;
				}
			}
			throw std::runtime_error("cannot create a Git checkout staging directory");
		}

		~checkout_staging()
		{
			if (!_directory.empty())
			{
				std::error_code ignored;
				std::filesystem::remove_all(_directory, ignored);
			}
		}

		const path &directory() const { return _directory; }
		void published() { _directory.clear(); }

	private:
		path _directory;
	};
}
#endif

std::filesystem::path x::checkout_git_dependency(const project_dependency &dependency, const std::filesystem::path &cache)
{
#ifdef XLANG_GIT_EXECUTABLE
	const auto reference = dependency.tag.empty() ? dependency.revision : "refs/tags/" + dependency.tag;
	const auto key = dependency.git + "\n" + reference + "\n" + dependency.revision;
	const auto name = sha256(std::as_bytes(std::span(key)));
	std::filesystem::create_directories(cache);
	const auto directory = std::filesystem::canonical(cache);
	const auto checkout = directory / name;
	if (!std::filesystem::exists(checkout))
	{
		checkout_staging staging(directory, name);
		const auto &work = staging.directory();
		if (dependency.revision.size() == 64)
			git(work, {"init", "--quiet", "--template=", "--object-format=sha256"});
		else
			git(work, {"init", "--quiet", "--template="});
		git(work, {"fetch", "--quiet", "--depth=1", "--no-tags", "--no-recurse-submodules", "--", dependency.git, reference});
		const auto commit = git(work, {"rev-parse", "--verify", "FETCH_HEAD^{commit}"});
		if (!dependency.revision.empty() && commit != dependency.revision)
			throw std::runtime_error("Git dependency revision mismatch");
		git(work, {"checkout", "--quiet", "--detach", "--no-recurse-submodules", commit});
		std::error_code error;
		std::filesystem::rename(work, checkout, error);
		if (!error)
			staging.published();
		else if (!std::filesystem::is_directory(checkout / ".git"))
			throw std::filesystem::filesystem_error("cannot publish the Git dependency checkout", work, checkout, error);
	}
	const auto git_dir = std::filesystem::symlink_status(checkout / ".git");
	if (!std::filesystem::is_directory(git_dir) || std::filesystem::is_symlink(std::filesystem::symlink_status(checkout)))
		throw std::runtime_error("invalid cached Git dependency checkout");
	const auto commit = git(checkout, {"rev-parse", "--verify", "HEAD^{commit}"});
	if (!dependency.revision.empty() && commit != dependency.revision)
		throw std::runtime_error("cached Git dependency revision mismatch");
	if (!git(checkout, {"status", "--porcelain", "--untracked-files=no"}).empty())
		throw std::runtime_error("cached Git dependency has modified source files");
	return checkout;
#else
	throw std::runtime_error("Git project dependencies require an xb build with Git available");
#endif
}
