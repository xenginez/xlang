import "std.async" as tasks;
import "std.fs" as fs;
import "std.io" as io;
import "std.time" as time;

func async main() {
	var directory = $"xlang-async-files-{time.monotonicNanoseconds()}";
	if (!fs.createDirectories(directory)) { throw "could not create a new example directory"; }
	var left = fs.join(directory, "left.txt");
	var right = fs.join(directory, "right.txt");
	defer {
		fs.remove(left);
		fs.remove(right);
		fs.remove(directory);
	}
	var writeLeft = tasks.writeText(left, "async");
	var writeRight = tasks.writeText(right, "files");
	await writeLeft;
	await writeRight;
	var readLeft = tasks.readText(left);
	var readRight = tasks.readText(right);
	io.println((await readLeft) + " " + (await readRight));
}
