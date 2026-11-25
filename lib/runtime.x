import "std.internal" as host;
import "std.fs" as fs;

public func reload(path: string) -> bool { return host.reloadModule(path); }

public struct ReloadEvent {
	path: string;
	changed: bool;
	error: string;
}

public func async watchReload(path: string, intervalMilliseconds: int32, onEvent: func(ReloadEvent)) {
	var target = fs.absolute(path);
	foreach (change : fs.watch(target, intervalMilliseconds)) {
		if (change.kind == fs.ChangeKind.Deleted) { continue; }
		var changed = false;
		var failure = "";
		try { changed = reload(target); }
		catch (error: string) { failure = error; }
		onEvent(ReloadEvent(target, changed, failure));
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
