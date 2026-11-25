import "./analyze.x" as analyze;
import "metrics", type=package as metrics;
import "std.container" as container;
import "std.json" as json;

func sensorRecord(name: string, summary: metrics.Summary) -> json.Value {
	return json.Value.objectValue(["name", "count", "min", "max", "mean", "alerts"], [
		json.Value.text(name),
		json.Value.number($"{summary.count}"),
		json.Value.number($"{summary.minimum}"),
		json.Value.number($"{summary.maximum}"),
		json.Value.number($"{metrics.mean(summary)}"),
		json.Value.number($"{summary.alerts}")
	]);
}

public func build(rows: analyze.Evaluation[], rejected: int32) -> string {
	var groups = container.StringMap<metrics.Summary>();
	foreach (row : rows) {
		var summary = groups.contains(row.sensor)
			? metrics.include(groups.get(row.sensor), row.degrees, row.alert)
			: metrics.start(row.degrees, row.alert);
		groups.set(row.sensor, summary);
	}
	var sensors = new json.Value[](groups.length());
	foreach (index : 0..len(sensors)) {
		var name = groups.keyAt(index);
		sensors[index] = sensorRecord(name, groups.get(name));
	}
	return json.encode(json.Value.objectValue(["readingCount", "rejectedCount", "sensors"], [
		json.Value.number($"{len(rows)}"),
		json.Value.number($"{rejected}"),
		json.Value.array(sensors)
	]));
}
