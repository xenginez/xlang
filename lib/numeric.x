import "std.internal" as host;

public var const pi: float64 = 3.141592653589793;
public var const e: float64 = 2.718281828459045;

public func min(a: int64, b: int64) -> int64 { return a < b ? a : b; }
public func max(a: int64, b: int64) -> int64 { return a > b ? a : b; }
public func abs(n: int64) -> int64 { return n < 0 ? -n : n; }
public func abs(n: float64) -> float64 { return n < 0.0 ? -n : n; }

public func clamp(n: int64, low: int64, high: int64) -> int64 {
	if (low > high) { throw "clamp bounds are reversed"; }
	return min(max(n, low), high);
}

public func gcd(a: int64, b: int64) -> int64 {
	while (b != 0) {
		var rest = a % b;
		a = b;
		b = rest;
	}
	return abs(a);
}

public func powInt(factor: int64, exponent: int32) -> int64 {
	if (exponent < 0) { throw "integer exponent must be nonnegative"; }
	var result: int64 = 1;
	while (exponent > 0) {
		if (exponent % 2 == 1) { result *= factor; }
		exponent /= 2;
		if (exponent > 0) { factor *= factor; }
	}
	return result;
}

public func sqrt(n: float64) -> float64 { return host.sqrt(n); }
public func pow(factor: float64, exponent: float64) -> float64 { return host.pow(factor, exponent); }
public func floor(n: float64) -> float64 { return host.floor(n); }
public func ceil(n: float64) -> float64 { return host.ceil(n); }
public func round(n: float64) -> float64 { return host.round(n); }
public func exp(n: float64) -> float64 { return host.exp(n); }
public func log(n: float64) -> float64 { return host.log(n); }
public func radians(degrees: float64) -> float64 { return degrees * pi / 180.0; }
public func degrees(radians: float64) -> float64 { return radians * 180.0 / pi; }
