import "std.internal" as host;
import "std.fs" as fs;
import "std.async" as tasks;

public func reload(path: string) -> bool { return host.reloadModule(path); }

public struct ReloadEvent {
	path: string;
	changed: bool;
	error: string;
}

func applyWatchedReload(target: string, onEvent: func(ReloadEvent)) {
	var changed = false;
	var failure = "";
	try { changed = reload(target); }
	catch (error: string) { failure = error; }
	onEvent(ReloadEvent(target, changed, failure));
}

func matchesWatchedFile(path: string, target: string) -> bool {
	if (path == target) { return true; }
	try { return fs.canonical(path) == fs.canonical(target); }
	catch (error: string) { return false; }
}

public func async watchReload(path: string, intervalMilliseconds: int32, onEvent: func(ReloadEvent)) {
	if (intervalMilliseconds <= 0) { throw "file watch interval must be positive"; }
	var target = fs.absolute(path);
	var directory = fs.parent(target);
	if (fs.directoryWatchAvailable() && fs.isDirectory(directory)) {
		var watcher = fs.openDirectoryWatcher(directory);
		defer { watcher.close(); }
		while (true) {
			var pause = tasks.sleep(intervalMilliseconds);
			defer { tasks.cancel(pause); }
			await pause;
			foreach (change : watcher.poll()) {
				if (change.kind == fs.ChangeKind.Deleted || !matchesWatchedFile(change.path, target) || !fs.isFile(target)) {
					continue;
				}
				applyWatchedReload(target, onEvent);
				break;
			}
		}
	}
	foreach (change : fs.watch(target, intervalMilliseconds)) {
		if (change.kind != fs.ChangeKind.Deleted) { applyWatchedReload(target, onEvent); }
	}
}

public struct CollectionStats {
	minorCollections: int64;
	fullCollections: int64;
	youngNodes: int64;
	oldNodes: int64;
	reclaimedNodes: int64;
	relocatedNodes: int64;
	relocatedBytes: int64;
	markSlices: int64;
	lastPauseNanoseconds: int64;
	maxPauseNanoseconds: int64;
}

public func compactionSlices() -> int64 { return host.gcCompactionSlices(); }

public func collectionStats() -> CollectionStats {
	var minor: int64 = 0;
	var full: int64 = 0;
	var young: int64 = 0;
	var old: int64 = 0;
	var reclaimed: int64 = 0;
	var moved: int64 = 0;
	var bytes: int64 = 0;
	var slices: int64 = 0;
	var lastPause: int64 = 0;
	var maxPause: int64 = 0;
	tuple(minor, full, young, old, reclaimed, moved, bytes, slices, lastPause, maxPause) = host.gcStats();
	return CollectionStats(minor, full, young, old, reclaimed, moved, bytes, slices, lastPause, maxPause);
}
