import io

public namespace fmt {
	public interface iformatable {
		public func format(spec: string) -> string;
	}

	public func fprint(file: io.stream, format: string, ...args);
	public func sprint(format: string, ...args) -> string;
}