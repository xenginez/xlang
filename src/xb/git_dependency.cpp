#include "git_dependency.h"

#include <chrono>
#include <stdexcept>
#include <thread>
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
#ifdef _WIN32
		arguments.insert(arguments.end(), {"-c", "core.longpaths=true"});
#endif
		arguments.insert(arguments.end(), command.begin(), command.end());
		const auto captured = x::capture_process(XLANG_GIT_EXECUTABLE, arguments, {});
		if (captured.status != 0)
			throw std::runtime_error("Git " + *command.begin() + " failed: " + process_text(captured.error));
		return process_text(captured.output);
	}

	class checkout_staging
	{
	public:
		explicit checkout_staging(const path &parent)
		{
			const auto serial = std::chrono::steady_clock::now().time_since_epoch().count();
			const auto prefix = ".tmp-" + std::to_string(x::current_process_id()) + "-" + std::to_string(serial);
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

	std::string check_checkout(const path &checkout)
	{
		const auto git_dir = std::filesystem::symlink_status(checkout / ".git");
		if (!std::filesystem::is_directory(git_dir) || std::filesystem::is_symlink(std::filesystem::symlink_status(checkout)))
			throw std::runtime_error("invalid cached Git dependency checkout");
		const auto commit = git(checkout, {"rev-parse", "--verify", "HEAD^{commit}"});
		if (!git(checkout, {"status", "--porcelain", "--untracked-files=no"}).empty())
			throw std::runtime_error("cached Git dependency has modified source files");
		return commit;
	}
}
#endif

x::git_checkout x::checkout_git_dependency(const project_dependency &dependency, const std::filesystem::path &cache,
	std::string_view locked_revision)
{
#ifdef XLANG_GIT_EXECUTABLE
	if (!locked_revision.empty() && !dependency.revision.empty() && locked_revision != dependency.revision)
		throw std::runtime_error("Git dependency revision differs from the lock");
	const auto required = locked_revision.empty() ? std::string_view(dependency.revision) : locked_revision;
	const auto reference = dependency.tag.empty() ? dependency.revision : "refs/tags/" + dependency.tag;
	const auto key = dependency.git + "\n" + reference + "\n" + dependency.revision;
	auto name = sha256(std::as_bytes(std::span(key)));
	std::filesystem::create_directories(cache);
	const auto directory = std::filesystem::canonical(cache);
	auto checkout = directory / name;
	if (!locked_revision.empty())
	{
		if (std::filesystem::exists(checkout))
		{
			const auto cached = check_checkout(checkout);
			if (cached == locked_revision)
				return {checkout, cached};
		}
		const auto pinned_key = key + "\n" + std::string(locked_revision);
		name = sha256(std::as_bytes(std::span(pinned_key)));
		checkout = directory / name;
	}
	if (!std::filesystem::exists(checkout))
	{
		checkout_staging staging(directory);
		const auto &work = staging.directory();
		if (required.size() == 64)
			git(work, {"init", "--quiet", "--template=", "--object-format=sha256"});
		else
			git(work, {"init", "--quiet", "--template="});
		const auto fetch_ref = locked_revision.empty() ? reference : std::string(locked_revision);
		git(work, {"fetch", "--quiet", "--depth=1", "--no-tags", "--no-recurse-submodules", "--", dependency.git, fetch_ref});
		const auto commit = git(work, {"rev-parse", "--verify", "FETCH_HEAD^{commit}"});
		if (!required.empty() && commit != required)
			throw std::runtime_error("Git dependency revision mismatch");
		git(work, {"checkout", "--quiet", "--detach", "--no-recurse-submodules", commit});
		std::error_code error;
		for (unsigned attempt = 0;; ++attempt)
		{
			std::filesystem::rename(work, checkout, error);
			if (error != std::errc::permission_denied || attempt == 5 || std::filesystem::exists(checkout))
				break;
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		}
		if (!error)
			staging.published();
		else if (!std::filesystem::is_directory(checkout / ".git"))
			throw std::filesystem::filesystem_error("cannot publish the Git dependency checkout", work, checkout, error);
	}
	const auto commit = check_checkout(checkout);
	if (!required.empty() && commit != required)
		throw std::runtime_error("cached Git dependency revision mismatch");
	return {checkout, commit};
#else
	throw std::runtime_error("Git project dependencies require an xb build with Git available");
#endif
}
