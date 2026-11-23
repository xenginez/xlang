public template<T> class List {
	var storage: object[] = [];
	var count: int32 = 0;

	public func length() -> int32 { return this.count; }
	public func empty() -> bool { return this.count == 0; }

	func checkIndex(index: int32) {
		if (index < 0 || index >= this.count) { throw "list index out of bounds"; }
	}

	public func get(index: int32) -> T {
		this.checkIndex(index);
		return cast<T>(this.storage[index]);
	}

	public func set(index: int32, value: T) {
		this.checkIndex(index);
		this.storage[index] = value;
	}

	public func push(value: T) {
		if (this.count == len(this.storage)) {
			var capacity = this.count == 0 ? 8 : this.count * 2;
			var grown = new object[](capacity);
			foreach (i : 0..this.count) { grown[i] = this.storage[i]; }
			this.storage = grown;
		}
		this.storage[this.count] = value;
		this.count++;
	}

	public func removeAt(index: int32) -> T {
		var value = this.get(index);
		this.count--;
		foreach (i : index..this.count) { this.storage[i] = this.storage[i + 1]; }
		this.storage[this.count] = null;
		return value;
	}

	public func pop() -> T { return this.removeAt(this.count - 1); }
	public func clear() { this.storage = []; this.count = 0; }

	public func toArray() -> T[] {
		var result = new T[](this.count);
		foreach (i : 0..this.count) { result[i] = this.get(i); }
		return result;
	}
}

public template<T> class Stack {
	var items: List<T> = List<T>();

	public func length() -> int32 { return this.items.length(); }
	public func empty() -> bool { return this.items.empty(); }
	public func push(value: T) { this.items.push(value); }
	public func pop() -> T { return this.items.pop(); }
	public func peek() -> T { return this.items.get(this.items.length() - 1); }
	public func clear() { this.items.clear(); }
}

public template<T> class Queue {
	var incoming: List<T> = List<T>();
	var outgoing: List<T> = List<T>();

	public func length() -> int32 { return this.incoming.length() + this.outgoing.length(); }
	public func empty() -> bool { return this.incoming.empty() && this.outgoing.empty(); }
	public func enqueue(value: T) { this.incoming.push(value); }

	func fillOutgoing() {
		if (this.outgoing.empty()) {
			while (!this.incoming.empty()) { this.outgoing.push(this.incoming.pop()); }
		}
	}

	public func dequeue() -> T {
		this.fillOutgoing();
		return this.outgoing.pop();
	}

	public func peek() -> T {
		this.fillOutgoing();
		return this.outgoing.get(this.outgoing.length() - 1);
	}
}

public template<T> class StringMap {
	var keys: List<string> = List<string>();
	var values: List<T> = List<T>();

	func indexOf(key: string) -> int32 {
		foreach (index : 0..this.keys.length()) {
			if (this.keys.get(index) == key) { return index; }
		}
		return -1;
	}

	public func length() -> int32 { return this.keys.length(); }
	public func contains(key: string) -> bool { return this.indexOf(key) >= 0; }

	public func get(key: string) -> T {
		var index = this.indexOf(key);
		if (index < 0) { throw "map key was not found"; }
		return this.values.get(index);
	}

	public func set(key: string, value: T) {
		var index = this.indexOf(key);
		if (index >= 0) { this.values.set(index, value); }
		else {
			this.keys.push(key);
			this.values.push(value);
		}
	}

	public func remove(key: string) -> bool {
		var index = this.indexOf(key);
		if (index < 0) { return false; }
		this.keys.removeAt(index);
		this.values.removeAt(index);
		return true;
	}

	public func keyAt(index: int32) -> string { return this.keys.get(index); }
}
