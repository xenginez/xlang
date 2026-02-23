namespace numeric {
	public template<T> constants
	where(is_integer(T)) {
	}
	public template<T> constants
	where(is_floating(T)) {
		public var pi: T = cast<T>(3.14159265358979323846);
	}

	public template<T> math
	where(is_integer(T)) {
		public func static abs(val: T) -> T;
		public func static sqrt(val: T) -> T;
		public func static pow(x: T, y: T) -> T;
		public func static exp(val: T) -> T;
		public func static log(val: T) -> T;
		public func static log10(val: T) -> T;
		public func static ceil(val: T) -> T;
		public func static floor(val: T) -> T;
		public func static round(val: T) -> T;
		public func static trunc(val: T) -> T;
	}

	public template<T> math
	where(is_floating(T)) {
		public func static abs(val: T) -> T;
		public func static sqrt(val: T) -> T;
		public func static pow(x: T, y: T) -> T;
		public func static exp(val: T) -> T;
		public func static log(val: T) -> T;
		public func static log10(val: T) -> T;
		public func static ceil(val: T) -> T;
		public func static floor(val: T) -> T;
		public func static round(val: T) -> T;
		public func static trunc(val: T) -> T;
	}
}


abs()
sqrt()
pow()
exp()
log()
log10()
ceil()
floor()
round()
trunc()

sin()
cos()
tan()
asin()
acos()
atan()
sinh()
cosh()
radians()
degrees()

factorial()
gamma()
erf()
max()
min()

random()
uniform(a, b)
normalvariate()