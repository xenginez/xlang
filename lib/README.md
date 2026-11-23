# xlang 标准库

标准模块使用 `import "std.<模块名>" as 别名;` 导入。编译器从标准库目录读取源码，泛型在使用处实例化。文件、进程、时钟和 TCP 等宿主操作由解释器提供，使用相同的 `.xmod` 构建流程。

```xlang
import "std.io" as io;
import "std.json" as json;

func main() {
	var message = json.parse('{"text":"你好","count":2}');
	io.println(message.get("text").asString());
}
```

| 模块 | 公共 API |
| --- | --- |
| `std.io` | `print`、`println`、`readLine` 和 `TextBuffer` |
| `std.fmt` | `format`、`print`、`println`。使用 `{}` 加 `string[]` 传参，`{{` 和 `}}` 输出字面花括号 |
| `std.encoding` | UTF-8 校验、字节转换、按字节切片、Unicode 标量计数及转换 |
| `std.numeric` | `int64` 最值、绝对值、限幅、最大公约数、整数幂，以及 `float64` 常量、幂、平方根、指数、对数、取整和角度转换 |
| `std.container` | `List<T>`、`Stack<T>`、`Queue<T>` 和按插入顺序遍历的 `StringMap<T>`。`List.toArray` 返回副本 |
| `std.json` | `parse`、`encode`、类型化访问和 `Value` 工厂。数字通过 `numberText` 保存原始精度和表示 |
| `std.regex` | `matches` 完整匹配、`search` 查找、`replaceAll` 字面替换 |
| `std.fs` | 字节和 UTF-8 文本读写、路径组合、目录枚举、元数据查询、创建目录和删除单个路径 |
| `std.os` | 平台、架构、工作目录和环境变量查询 |
| `std.time` | Unix 毫秒时间、单调纳秒时间、异步休眠和毫秒换算 |
| `std.processing` | `currentId` 和 `run(executable, arguments)`。直接启动指定可执行文件并等待退出，返回退出码 |
| `std.threading` | 当前宿主线程标识、硬件并发数，以及调度器的异步休眠和让步 |
| `std.sync` | 协作式任务适用的 `Mutex`、`Semaphore`、`CountDownLatch` 和异步等待 |
| `std.concurrent` | `launch`、`join` 和 `mapOrdered`。结果按输入顺序排列，执行由协作式调度器管理 |
| `std.net` | 同步 TCP 监听、连接、接收、发送、超时和关闭，地址使用数字 IPv4 或 IPv6 |

## 输入、错误和资源

- 标准库将可恢复的操作错误抛为字符串。用 `try … catch (error: string)` 处理格式错误、文件失败、没有对应环境变量或连接超时等情况。`io.readLine` 返回空字符串表示空行，EOF 抛出异常。
- `fs.writeBytes` 和 `fs.writeText` 原子替换目标，`fs.list` 返回排序后的直接子项名称。`fs.remove` 删除文件、链接或空目录。`fs.readBytes` 的单次读取上限为 1 MiB。
- `json.parse` 校验 UTF-8、转义、代理对和数字文法，拒绝重复键和尾随内容。JSON 值通过工厂构造，数组和对象工厂复制调用者传入的数组。
- 正则按 Unicode 标量处理字符，支持分组、选择、字符类、锚点和 `*`、`+`、`?`。整数偏移按 UTF-8 字节计算，未命中返回 `-1`。匹配采用最左最长规则，并限制模式大小和匹配工作量。
- TCP 的 `receive(maximum)` 可返回少于请求的字节，空数组表示对端已关闭。`receiveExactly` 在提前结束时抛出异常。用 `defer { connection.close(); }` 释放连接。同步操作有超时，会占用调用方所在的解释器线程。
- `sync` 的获取和等待在协作式调度器中运行。持有锁后可用 `defer` 释放。锁和信号量状态由同一解释器管理。

## 编译与测试

`xlang.standard_library` 会分别编译所有标准库模块，再运行覆盖源码导入、二进制模块链接、错误处理、子进程和本机 TCP 回环的测试。

```sh
ctest --test-dir build -C Debug -R xlang.standard_library --output-on-failure
```
