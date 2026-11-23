import "std.internal" as host;

public func platform() -> string { return host.platform(); }
public func architecture() -> string { return host.architecture(); }
public func currentDirectory() -> string { return host.currentDirectory(); }
public func hasEnv(name: string) -> bool { return host.environmentHas(name); }
public func getEnv(name: string) -> string { return host.environmentGet(name); }
