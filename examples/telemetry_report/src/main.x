import "./analyze.x" as analyze;
import "./input.x" as input;
import "./report.x" as report;
import "std.async" as tasks;
import "std.io" as io;

func async main() {
	var contents = await tasks.readText("data/readings.txt");
	var parsed = input.parse(contents);
	var evaluated = await analyze.evaluate(parsed.readings);
	io.println(report.build(evaluated, parsed.rejected));
}
