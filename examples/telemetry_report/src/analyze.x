import "./input.x" as input;
import "std.concurrent" as concurrent;

public struct Evaluation {
	sensor: string;
	degrees: int32;
	alert: bool;
}

public func async evaluate(readings: input.Reading[]) -> Evaluation[] {
	return await concurrent.parallelMapOrdered<input.Reading, Evaluation>(readings,
		func(reading: input.Reading) -> Evaluation {
			var alert = reading.degrees < 5 || reading.degrees > 30;
			return Evaluation(reading.sensor, reading.degrees, alert);
		});
}
