public namespace threading {
	public var thread_local const id: uint64 = 0;

	public class token {

	}

	public class thread {
		public using worker_callback_t = func(tk: token);

		start()
		join()
		detach()
		joinable()
		interrupt()
	}

	public class thread_pool {

	}
}