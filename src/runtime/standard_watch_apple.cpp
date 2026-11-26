#include "standard_watch_apple.h"

#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>
#include <unistd.h>

#include <iterator>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace
{
	constexpr std::size_t max_events = 32768;
	constexpr const char *overflow = "directory watch event queue overflowed";

	bool same_filename(const std::filesystem::path &left, const std::filesystem::path &right, bool case_sensitive)
	{
		if (left == right)
			return true;
		const auto a = CFStringCreateWithFileSystemRepresentation(kCFAllocatorDefault, left.c_str());
		const auto b = CFStringCreateWithFileSystemRepresentation(kCFAllocatorDefault, right.c_str());
		CFStringCompareFlags flags = kCFCompareNonliteral;
		if (!case_sensitive)
			flags |= kCFCompareCaseInsensitive;
		const auto equal = a && b && CFStringCompare(a, b, flags) == kCFCompareEqualTo;
		if (a) CFRelease(a);
		if (b) CFRelease(b);
		return equal;
	}

	void append(std::vector<std::string> &events, const char *kind, const std::filesystem::path &path)
	{
		if (events.size() >= max_events * 2)
			throw std::runtime_error(overflow);
		const auto name = path.u8string();
		events.emplace_back(kind);
		events.emplace_back(reinterpret_cast<const char *>(name.data()), name.size());
	}
}

struct x::apple_directory_watcher::state
{
	state(const std::filesystem::path &path, std::filesystem::path file, bool recursive)
		: root(std::filesystem::canonical(path)), filename(std::move(file)), recursive(recursive),
			case_sensitive(pathconf(root.c_str(), _PC_CASE_SENSITIVE) != 0)
	{
		if (!std::filesystem::is_directory(root))
			throw std::runtime_error("cannot open directory watcher");
		const auto name = CFStringCreateWithFileSystemRepresentation(kCFAllocatorDefault, root.c_str());
		if (!name)
			throw std::runtime_error("cannot encode directory watch path");
		const void *entries[] = {name};
		const auto paths = CFArrayCreate(kCFAllocatorDefault, entries, 1, &kCFTypeArrayCallBacks);
		CFRelease(name);
		if (!paths)
			throw std::runtime_error("cannot initialize directory watch paths");
		FSEventStreamContext context{};
		context.info = this;
		stream = FSEventStreamCreate(kCFAllocatorDefault, collect, &context, paths, kFSEventStreamEventIdSinceNow,
			0.01, kFSEventStreamCreateFlagFileEvents | kFSEventStreamCreateFlagNoDefer | kFSEventStreamCreateFlagWatchRoot);
		CFRelease(paths);
		if (!stream)
			throw std::runtime_error("cannot initialize directory event stream");
		queue = dispatch_queue_create("xlang.directory-watch", DISPATCH_QUEUE_SERIAL);
		if (!queue)
		{
			FSEventStreamRelease(stream);
			throw std::runtime_error("cannot initialize directory event queue");
		}
		FSEventStreamSetDispatchQueue(stream, queue);
		if (!FSEventStreamStart(stream))
		{
			release();
			throw std::runtime_error("cannot monitor directory changes");
		}
	}

	~state()
	{
		FSEventStreamStop(stream);
		release();
	}

	void release()
	{
		FSEventStreamInvalidate(stream);
		dispatch_sync_f(queue, nullptr, [](void *) {});
		FSEventStreamRelease(stream);
		dispatch_release(queue);
	}

	void collect_one(std::vector<std::string> &batch, const char *raw, FSEventStreamEventFlags flags) const
	{
		const std::filesystem::path absolute(raw);
		const auto relative = absolute.lexically_relative(root);
		if (relative.empty() || relative == "." || *relative.begin() == "..")
			return;
		if (!recursive && relative.has_parent_path())
			return;
		if (!filename.empty() && !same_filename(relative, filename, case_sensitive))
			return;
		const auto created = (flags & kFSEventStreamEventFlagItemCreated) != 0;
		const auto removed = (flags & kFSEventStreamEventFlagItemRemoved) != 0;
		constexpr auto modifications = kFSEventStreamEventFlagItemModified |
			kFSEventStreamEventFlagItemInodeMetaMod | kFSEventStreamEventFlagItemFinderInfoMod |
			kFSEventStreamEventFlagItemChangeOwner | kFSEventStreamEventFlagItemXattrMod;
		if (created) append(batch, "create", relative);
		if (flags & modifications) append(batch, "modify", relative);
		if (removed) append(batch, "delete", relative);
		if ((flags & kFSEventStreamEventFlagItemRenamed) && !created && !removed)
		{
			std::error_code error;
			const auto present = std::filesystem::exists(std::filesystem::symlink_status(absolute, error));
			if (error && error != std::errc::no_such_file_or_directory && error != std::errc::not_a_directory)
				throw std::system_error(error, "cannot inspect renamed path");
			append(batch, present ? "create" : "delete", relative);
		}
	}

	static void collect(ConstFSEventStreamRef, void *context, std::size_t count, void *paths,
		const FSEventStreamEventFlags flags[], const FSEventStreamEventId[]) noexcept
	{
		auto &self = *static_cast<state *>(context);
		const auto names = static_cast<char **>(paths);
		std::vector<std::string> batch;
		const char *failure = nullptr;
		try
		{
			for (std::size_t i = 0; i < count; ++i)
			{
				constexpr auto drops = kFSEventStreamEventFlagMustScanSubDirs | kFSEventStreamEventFlagUserDropped |
					kFSEventStreamEventFlagKernelDropped | kFSEventStreamEventFlagEventIdsWrapped;
				if (flags[i] & drops) { failure = overflow; break; }
				if (flags[i] & kFSEventStreamEventFlagRootChanged)
				{
					failure = "watched directory is no longer available";
					break;
				}
				self.collect_one(batch, names[i], flags[i]);
			}
		}
		catch (...) { failure = "cannot collect directory watch events"; }
		std::lock_guard lock(self.mutex);
		if (self.failure)
			return;
		if (!failure && batch.size() > max_events * 2 - self.pending.size())
			failure = overflow;
		if (!failure)
			try
			{
				self.pending.insert(self.pending.end(), std::make_move_iterator(batch.begin()),
					std::make_move_iterator(batch.end()));
			}
			catch (...) { failure = "cannot collect directory watch events"; }
		if (failure)
		{
			self.pending.clear();
			self.failure = failure;
		}
	}

	std::filesystem::path root, filename;
	bool recursive, case_sensitive;
	FSEventStreamRef stream = nullptr;
	dispatch_queue_t queue = nullptr;
	std::mutex mutex;
	std::vector<std::string> pending;
	const char *failure = nullptr;
};

x::apple_directory_watcher::apple_directory_watcher(const std::filesystem::path &root,
	std::filesystem::path file, bool recursive)
	: _state(std::make_unique<state>(root, std::move(file), recursive)) {}

x::apple_directory_watcher::~apple_directory_watcher() = default;

std::vector<std::string> x::apple_directory_watcher::poll()
{
	std::lock_guard lock(_state->mutex);
	if (_state->failure)
		throw std::runtime_error(_state->failure);
	return std::exchange(_state->pending, {});
}
