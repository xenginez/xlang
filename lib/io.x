import "std.internal" as host;

public func print(text: string) { host.print(text); }
public func println(text: string) { host.println(text); }
public func readLine() -> string { return host.readLine(); }

public class TextBuffer {
	var text: string = "";

	public func write(value: string) { this.text += value; }
	public func writeLine(value: string) { this.text += value + "\n"; }
	public func contents() -> string { return this.text; }
	public func clear() { this.text = ""; }
}
