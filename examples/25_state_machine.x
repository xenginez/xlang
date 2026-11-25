import "std.io" as io;

enum State { Idle, Running, Complete }
enum Event { Start, Finish, Reset }

func transition(state: State, event: Event, result: int32) -> State, string {
	return match ((state, (event, result))) {
		(State.Idle, (Event.Start, _)) => (State.Running, "started"),
		(State.Running, (Event.Finish, 0)) => (State.Complete, "finished"),
		(State.Running, (Event.Finish, var code)) if code != 0 => (State.Idle, $"failed with code {code}"),
		(State.Complete, (Event.Reset, _)) => (State.Idle, "reset"),
		_ => (state, "ignored")
	};
}

func main() {
	var state = State.Idle;
	var message = "";
	tuple(state, message) = transition(state, Event.Start, 0);
	io.println(message);
	tuple(state, message) = transition(state, Event.Finish, 9);
	io.println(message);
	tuple(state, message) = transition(state, Event.Start, 0);
	tuple(state, message) = transition(state, Event.Finish, 0);
	io.println(message);
}
