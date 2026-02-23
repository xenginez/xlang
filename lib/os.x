public namespace os {
	public enum arch_t {
		x64,
		mips,
		arm64,
		riscv,
	}
	public enum platform_t {
		web,
		ios,
		linux,
		macos,
		windows,
		android,
	}

	public var static const arch: arch_t;

	public var static const platform: platform_t;

	public func static get_env(name: string) -> string;

	public func static set_env(name: string, value: string);

	public func static environ() -> string[];

	public func static sleep(ms: uint64);
	
	public func static usleep(ns: uint64);
}