public struct Summary {
	count: int32;
	sum: int64;
	minimum: int32;
	maximum: int32;
	alerts: int32;
}

public func start(value: int32, alert: bool) -> Summary {
	return Summary(1, cast<int64>(value), value, value, alert ? 1 : 0);
}

public func include(summary: Summary, value: int32, alert: bool) -> Summary {
	var minimum = value < summary.minimum ? value : summary.minimum;
	var maximum = value > summary.maximum ? value : summary.maximum;
	return Summary(summary.count + 1, summary.sum + cast<int64>(value), minimum, maximum,
		summary.alerts + (alert ? 1 : 0));
}

public func mean(summary: Summary) -> float64 {
	return cast<float64>(summary.sum) / cast<float64>(summary.count);
}
