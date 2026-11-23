public template<T> func async launch(operation: func() -> T) -> T {
	yield;
	return operation();
}

public template<T> func async join(tasks: task<T>[]) -> T[] {
	var result = new T[](len(tasks));
	foreach (pending, index : tasks) { result[index] = await pending; }
	return result;
}

template<T, U> func async apply(value: T, operation: func(T) -> U) -> U {
	yield;
	return operation(value);
}

public template<T, U> func async mapOrdered(values: T[], operation: func(T) -> U) -> U[] {
	var pending = new task<U>[](len(values));
	foreach (value, index : values) { pending[index] = apply<T, U>(value, operation); }
	return await join<U>(pending);
}
