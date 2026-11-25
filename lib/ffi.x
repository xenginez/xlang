import "std.internal" as host;

public func callbacksAvailable() -> bool { return host.ffiCallbacksAvailable(); }
public func retain(callback: object) -> cptr { return host.ffiRetainCallback(callback, false); }
public func retainDeferred(callback: object) -> cptr { return host.ffiRetainCallback(callback, true); }
public func release(callback: cptr) -> bool { return host.ffiReleaseCallback(callback); }
