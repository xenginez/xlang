public namespace processing {
	public using pid_t = uint64;

	public var static const id: pid_t = 0;

	public func static get_processes() -> process[];

	public func static fork() -> pid_t, process?;

	public class process {
		pid();
		start();
		kill();
		terminate();
		redirect();
		daemon();
		wait_for_exit();
	}

	public class pipe {

	}

	public class shared_memory {

	}
}