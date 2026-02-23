public namespace io {
	public enum seekdir {
		beg,
		cur,
		end,
	}

	public interface ireadable<T> {
		public using data_t = T;
		public func const can_read() -> bool;
		public func read(size: uint64) -> data_t;
		public func read(readsize: uint64, outbuf: data_t) -> uint64;
	}

	public interface iwritable<T> {
		public using data_t = T;
		public func const can_write() -> bool;
		public func write(data: data_t) -> uint64;
	}

	public interface iseekable {
		public func const can_seek() -> bool;
		public func const tell() -> int64;
		public func seek(pos: int64, dir: seekdir) -> int64;
	}

	public class bytestream : object, ireadable<byte[]>, iwritable<byte[]>, iseekable {
		public func virtual close();
	}

	public class stringstream : object, ireadable<string>, iwritable<string>, iseekable {
		public func virtual close();
	}

	public template serialize<T> {
		public stream_t = T;

	}

	public template deserialize<T> {
		public stream_t = T;

	}
}