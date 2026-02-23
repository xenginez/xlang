public namespace net {
	public using socket_t = uint64;

	public class mac {
		
	}

	public enum ip_t {
		IPV4,
		IPV6,
	}

	public class ip {
		public func virtual const type() -> ip_t;
		public func virtual const to_string() -> string;
		public func static from_string(str: string) -> ip;
	}

	public class ipv4 : ip {

	}

	public class ipv6 : ip {

	}

	public class endpoint {
		public var addr: ip = null;
		public var port: uint16 = 0;
	}

	public class tcp {
		public func static accept(host: string, port: uint16) -> acceptor;
		public func static connect(addr: string, port: uint16) -> connection;

		public class acceptor {
			
		}

		public class connection {

		}
	}

	public class udp {

	}

	public class icmp {

	}

	public class http {
		public func static get(req: request) -> response;
		public func static post(req: request) -> response;

		public class request {

		}

		public class response {

		}

		public class client {

		}

		public class server {

		}
	}

	public class https {

	}

	public class websocket {

	}
}