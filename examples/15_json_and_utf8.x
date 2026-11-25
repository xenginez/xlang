import "std.encoding" as encoding;
import "std.io" as io;
import "std.json" as json;

func main() {
	var input = json.parse('{"title":"你好","active":true,"tags":["demo","json"]}');
	var title = input.get("title").asString();
	var tag = input.get("tags").at(0).asString();
	var summary = json.Value.objectValue(["tag", "active"], [json.Value.text(tag), input.get("active")]);
	io.println($"Title: {title} ({encoding.codePointCount(title)} Unicode scalars)");
	io.println(json.encode(summary));
}
