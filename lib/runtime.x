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
