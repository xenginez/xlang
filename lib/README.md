# xlang 标准库

标准模块使用 `import "std.<模块名>" as 别名;` 导入。编译器从标准库目录读取源码，泛型在使用处实例化。文件、进程、时钟和套接字等宿主操作由解释器提供，使用相同的 `.xmod` 构建流程。模块划分见 [标准库设计](../docs/lib.md)。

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
| `std.text` | `find`、`contains`、`startsWith`、`endsWith`、`split`、`join` 和 `trimAscii` |
| `std.encoding` | UTF-8 校验、字节转换、按字节切片、Unicode 标量计数及转换 |
| `std.numeric` | `int64` 最值、绝对值、限幅、最大公约数、整数幂，以及 `float64` 常量、幂、平方根、指数、对数、取整和角度转换 |
| `std.container` | `List<T>`、`Stack<T>`、`Queue<T>` 和按插入顺序遍历的 `StringMap<T>`。`List.toArray` 返回副本 |
| `std.json` | `parse`、`encode`、类型化访问和 `Value` 工厂。数字通过 `numberText` 保存原始精度和表示 |
| `std.regex` | `matches` 完整匹配、`search` 查找、`replaceAll` 字面替换 |
| `std.fs` | 同步和异步字节读写、UTF-8 文本、分段文件流、路径处理、目录枚举和路径变更监听 |
| `std.os` | 平台、架构、工作目录和环境变量查询 |
| `std.time` | Unix 毫秒时间、单调纳秒时间、异步休眠和毫秒换算 |
| `std.processing` | 当前进程 ID、启动并等待子进程，以及通过管道收发子进程的字节输入和输出 |
| `std.threading` | 并行执行、跨 VM 通道、共享原子整数和任务时间片，以及线程标识、异步休眠和让步 |
| `std.async` | `sleep`、异步 `readText`、`writeText` 和 `cancel` |
| `std.sync` | 协作式任务适用的 `Mutex`、`Semaphore`、`CountDownLatch` 和异步等待 |
| `std.concurrent` | 协作式任务组合、有界 `Channel<T>`，以及按输入顺序返回结果的 `parallelMapOrdered` |
| `std.net` | 主机名解析、TCP、UDP 和 TLS 客户端套接字，提供可取消的异步建连与收发 |
| `std.http` | HTTP/HTTPS 客户端、HTTP/1.1 流式服务端和 WebSocket 客户端与服务端 |
| `std.http2` | HTTP/2 多路复用服务端，支持明文连接和协商了 `h2` 的 TLS 连接 |
| `std.http3` | HTTP/3 多路复用服务端，使用 QUIC 与 TLS |
| `std.ffi` | 保留 C 回调、将其他线程的 C 通知交给原 VM、释放回调绑定 |
| `std.runtime` | 在原 VM 内替换经过校验的兼容模块代码 |

## 输入、错误和资源

- 标准库将可恢复的操作错误抛为字符串。用 `try … catch (error: string)` 处理格式错误、文件失败、没有对应环境变量或连接超时等情况。`io.readLine` 返回空字符串表示空行，EOF 抛出异常。
- `text.find` 返回从零开始的 UTF-8 字节偏移，未找到时返回 `-1`。`split` 保留空字段，分隔符须为非空字符串。`trimAscii` 去除两端 ASCII 空白。
- `fs.writeBytes` 和 `fs.writeText` 原子替换目标，`fs.list` 返回排序后的直接子项名称。`fs.remove` 删除文件、链接或空目录。`fs.readBytes` 的单次读取上限为 1 MiB。
- `fs.openRead(path)` 返回可分段 `read(maximum)` 和 `seek(offset)` 的读流。每次读取 1 字节至 1 MiB，文件末尾返回空数组。`fs.openWrite(path)` 截断旧文件，`fs.openAppend(path)` 在文件末尾写入，两者都提供 `write(bytes)` 和 `flush()`。流直接读写文件，可用 `defer` 调用 `close()`，重复关闭安全。`absolute` 生成绝对路径，`canonical` 解析已存在路径中的符号链接，`isAbsolute` 检查路径格式。
- `json.parse` 校验 UTF-8、转义、代理对和数字文法，拒绝重复键和尾随内容。JSON 值通过工厂构造，数组和对象工厂复制调用者传入的数组。
- 正则按 Unicode 标量处理字符，支持分组、选择、字符类、锚点和 `*`、`+`、`?`。整数偏移按 UTF-8 字节计算，未命中返回 `-1`。匹配采用最左最长规则，并限制模式大小和匹配工作量。
- `sync` 的获取和等待在协作式调度器中运行。持有锁后可用 `defer` 释放。锁和信号量状态由同一解释器管理。

## 套接字

- `net.resolve(hostname)` 返回系统解析器给出的数字 IPv4/IPv6 地址。TCP `connect(host, port)` 接受主机名和数字地址，依次尝试候选地址。监听与 UDP 绑定接受数字地址，端口 `0` 让系统分配端口，可通过 `localPort()` 查询。
- `resolveAsync(hostname)` 和 `connectAsync(host, port)` 在后台解析主机名。`connectAsync` 使用非阻塞套接字建连，超时从开始解析时计算。可传入毫秒超时，默认 5 秒。取消会结束 VM 中的等待并关闭尚未交付的连接，已开始的系统 DNS 调用由系统解析器收尾。
- TCP 的 `receive(maximum)` 和 `receiveAsync(maximum)` 可返回少于请求的字节，空数组表示对端结束发送。`receiveExactly` 在提前结束时抛出异常。`acceptAsync`、`sendAllAsync` 和 `receiveAsync` 返回任务。同一个 TCP 套接字可同时读和写，单次只能有一个尚未完成的发送。`shutdownWrite()` 在发送完成后关闭写方向，读方向仍可接收对端响应。
- `net.bindUdp(address, port)` 创建 UDP 套接字。用 `sendTo(peer: Endpoint, data: byte[])` 或 `await sendToAsync(peer, data)` 发送单个数据报。目的地址为与本地套接字同一地址族的数字地址，单个数据报最多 65,507 字节。`receive()` 和 `await receiveAsync()` 返回 `Datagram`，其中 `data` 是完整数据，`peer` 是发送方。空数据报仍是有效消息。
- 同步网络调用会占用解释器线程。异步套接字操作等待时，调度器可运行其他任务。套接字默认超时为 5 秒，可用 `setTimeout` 为后续操作设置超时。DNS 查询使用系统解析器的超时。

启用 `XLANG_ENABLE_HTTP` 后，`net.connectTlsAsync(hostname, port, timeoutMs, caFile)` 建立经证书和主机名校验的 TLS 客户端连接。`caFile` 为空时使用后端配置的信任来源。传入 CA 文件时使用 PEM 格式。握手完成后可通过 `sendAllAsync` 和 `receiveAsync` 读写任意字节，单个连接允许同时等待一次读和一次写。取消写入会关闭连接。使用结束后调用 `close()`。

配置 CMake 时启用 `-DXLANG_ENABLE_TLS_SERVER=ON`，并通过 `OPENSSL_ROOT_DIR` 或 `CMAKE_PREFIX_PATH` 指定 OpenSSL 3.0 或更新版本。`net.tlsServerAvailable()` 查询当前构建是否提供 TLS 服务端。用 `net.listenTls(address, port, certificateFile, keyFile)` 建立监听器，证书链和未加密的私钥使用 PEM 文件。`await listener.acceptAsync(timeoutMs)` 等待 TLS 1.2 或更新版本的握手完成，返回支持异步收发的套接字。取消已提交的读写会释放该连接。

`net.listenTls(address, port, certificateFile, keyFile, protocols)` 启用 ALPN。协议列表按服务端优先级排列，客户端提供列表时须有共同协议。连接的 `applicationProtocol()` 返回协商结果，未协商时返回空字符串。

## HTTP 与 HTTPS

配置 CMake 时启用 `-DXLANG_ENABLE_HTTP=ON`，并通过 `CMAKE_PREFIX_PATH` 或 `CURL_DIR` 指定支持 HTTPS 和异步 DNS 的 libcurl 7.85 或更新版本。`http.available()` 可查询当前运行时的 HTTP 支持状态。

```xlang
import "std.http" as http;
import "std.encoding" as encoding;
import "std.io" as io;

func async main() {
	var response = await http.getAsync("https://example.com/");
	if (response.status == 200) { io.println(encoding.decodeUtf8(response.body)); }
}
```

- 用 `Request(method, url, headers, body)` 构造请求。头部由 `Header(name, value)` 构成，正文使用 `byte[]`。客户端负责设置消息长度和传输分帧。
- `Response` 提供 `status`、`headers` 和 `body`。最终响应的头部名称转换为 ASCII 小写，重复字段保持顺序。重定向状态和 HTTP 错误状态作为普通响应返回，调用者可根据状态和 `location` 头部决定下一步。
- 默认请求超时为 5 秒。用 `Options(timeoutMs, caFile)` 设置超时和可选的 PEM CA 文件。CA 路径为空时使用 libcurl 配置的信任来源。HTTPS 校验证书和主机名。
- `send` 和 `get` 等缓冲接口的请求和响应正文各限 1 MiB，头部各限 64 KiB。传输、超时和校验错误通过字符串异常返回。异步请求支持 `std.async.cancel`。

`await http.openStream(method, url, headers, length, options)` 打开流式 HTTP 或 HTTPS 请求。省略 `options` 时使用默认超时和信任来源。用 `length` 声明正文长度，传入 `-1` 使用分块编码，再逐段调用 `await request.write(bytes)`。调用 `await request.finish()` 完成上传并得到响应流，响应的 `status()` 和 `headers()` 可立即读取。用 `await response.read(maximum)` 按块下载，读到正文末尾时返回空数组。各块受字节数组上限约束，整个流可以超过 1 MiB。提前结束时调用当前流的 `close()`。

`http.listen(address, port)` 启动 HTTP/1.1 服务端。启用 TLS 服务端后，`http.listenTls(address, port, certificateFile, keyFile)` 可使用相同的处理器服务 HTTPS 和 WSS。端口设为 0 时可用 `Server.port()` 查询实际端口。

- `await server.accept(timeoutMs)` 接收请求头并设置客户端连接的 I/O 超时。每条连接处理一个请求。处理请求后用 `request.close()` 释放连接，可将其放在 `defer` 中。
- `await request.read(maximum)` 分段读取请求体，返回空数组时请求体结束。支持 `Content-Length` 和分块编码。请求含 `Expect: 100-continue` 时，首次读取请求体会发送临时响应。
- `await request.startResponse(status, reason, headers, length)` 开始写响应。传入已知长度或用 `-1` 启用分块编码，再依次调用 `await response.write(bytes)` 和 `await response.finish()`。`finish()` 完成 HTTP 帧并关闭连接。
- `await server.acceptConnection(timeoutMs)` 建立可复用的 HTTP/1.1 会话。用 `await connection.nextRequest()` 逐个处理请求，读完整个请求体并完成响应后即可处理下一个。客户端要求关闭或响应启动时仍有未读的请求体，响应发完后连接会关闭。连接正常结束时 `nextRequest()` 返回 `null`。将 `connection.close()` 放在会话的 `defer` 中。

服务端按 [RFC 9112](https://www.rfc-editor.org/rfc/rfc9112.html) 解析 HTTP/1.1 请求边界。

在 HTTP 处理器中调用 `await request.upgradeWebSocket(subprotocol)` 可升级到 WebSocket。用空字符串省略子协议，用 `request.header("Origin")` 读取来源并应用服务的来源策略。升级后由返回的 WebSocket 管理连接。

客户端通过 `await http.connectWebSocket(url, subprotocol)` 连接 `ws://` 或 `wss://`。需要发送自定义头部或设置 TLS 信任来源时，使用 `connectWebSocket(url, subprotocol, headers, options)`。`wss://` 使用 TLS 套接字校验服务器证书与主机名。

`await ws.sendBinaryStream(parts)` 从 `generator<byte[]>` 分段发送一条二进制消息。`foreach (fragment : ws.receiveFragments())` 分段读取一条消息，`fragment.opcode` 表示消息类型，`finalFragment` 标记结尾。接收块最多 64 KiB，大帧也按块交付，缓冲式 `receive()` 的整条消息上限为 1 MiB。文本校验跨块进行，提前退出未读完的消息会关闭连接。

- `await socket.receive()` 返回合并后的完整消息，`opcode` 为 1 时是 UTF-8 文本，为 2 时是二进制，为 8 时是对端关闭消息。接收过程中自动应答 ping。
- `await socket.sendText(text)` 和 `await socket.sendBinary(bytes)` 发送消息。消息最大 1 MiB。
- `await socket.close(code, reason)` 发送关闭帧，然后可用 `receive()` 等待对端应答。`socket.abort()` 可立即释放连接，适合放在 `defer` 中。

握手与帧格式遵循 [RFC 6455](https://www.rfc-editor.org/rfc/rfc6455.html)。

在 `request.upgradeWebSocket(subprotocol, true)` 或 `connectWebSocket(url, subprotocol, headers, options, true)` 中开启 `permessage-deflate` 协商，使用 `ws.compressionEnabled()` 查询连接的协商结果。压缩字典按消息重置。`sendText` 和 `sendBinary` 在压缩能减小消息时使用压缩，`sendBinaryStream` 直接发送各段。`receiveFragments` 按最多 64 KiB 的解压块交付数据，`receive` 的 1 MiB 上限按解压后的长度计算。[RFC 7692](https://www.rfc-editor.org/rfc/rfc7692.html)

## HTTP/2

用 `-DXLANG_ENABLE_HTTP2=ON` 和 nghttp2 1.61 或更新版本构建运行时。启用 `XLANG_ENABLE_TLS_SERVER` 后，`http2.listenTls(address, port, certificate, key)` 可通过 ALPN 接受 `h2`。明文 `http2.listen(address, port)` 接受直接发送 HTTP/2 连接前言的客户端。`http2.available()` 查询当前构建的支持状态。

- `await server.accept(timeoutMs)` 返回一个 HTTP/2 连接，`await connection.accept()` 读取下一条完成上传的请求，连接正常结束时返回 `null`。同一连接可以连续接收请求，并把各个请求交给独立任务处理。
- `request.method()`、`target()`、`scheme()`、`authority()`、`headers()` 和 `body()` 提供请求数据。通过 `await request.respond(status, headers, body)` 发送响应，发送会等待对端的流量窗口。
- 请求和响应正文分别缓冲，单条正文上限为 1 MiB。请求超出正文上限时重置该流。用 `connection.close()` 和 `server.close()` 释放连接和监听器。

## HTTP/3

用 `-DXLANG_ENABLE_HTTP3=ON`、支持 QUIC 的 OpenSSL 3.5 或更新版本和 nghttp3 1.12 或更新版本构建运行时。`http3.available()` 查询当前构建的支持状态。`http3.listen(address, port, certificate, key)` 在 UDP 上监听，通过 TLS 协商 `h3`。用端口 `0` 请求临时端口，随后调用 `server.port()`。

`await server.accept(timeoutMs)` 接受连接，`await connection.accept()` 读取已完成上传的请求。同一连接可并行处理多个请求。响应头使用 `http.Header`，通过 `await request.respond(status, headers, body)` 发送。请求和响应逐条缓冲，单条正文上限为 1 MiB。请求超限会重置该流。用 `connection.close()` 和 `server.close()` 释放连接与监听器。

## 通道与取消

- `Channel<T>(capacity)` 按先进先出传值。`await channel.send(value)` 等待缓冲区有空位，`await channel.receive()` 等待出现可读值。`trySend` 在缓冲区满时返回 `false`，`take` 立即读取。关闭会唤醒等待者，拒绝后续发送，允许读完缓冲。通道关闭且已读空时，读取抛出 `"channel is closed"`。
- `tasks.cancel(pending)` 请求取消任意 `task<T>`，返回请求是否被接受。协作式任务在开始或恢复执行时收到取消，已经注册的 `defer` 和 `finally` 正常运行。等待被取消的任务会收到 `"task cancelled"`。计时器、异步套接字和 HTTP 请求可以取消，异步文件请求在后台线程取走前可以取消。
- 任务的取消独立处理。需要同时结束父任务等待的其他任务时，可以在其清理代码中逐个请求取消。取消套接字操作后，已经收发的字节仍然有效。

## 并行任务

```xlang
import "std.threading" as threading;
import "std.io" as io;

func async main() {
	var seed = 6;
	var pending = threading.spawn<int32>(func([seed]) -> int32 { return seed * 7; });
	io.println($"result = {await pending}");
}
```

- `spawn` 接受无参数的函数值，也支持返回 `void` 的函数。每项工作使用独立 VM，在运行函数前初始化可执行模块及其依赖中的全局变量。文件和原生库等宿主资源仍由进程共享。
- `spawnShared` 接受同样的函数值，在当前 VM 中创建任务。任务共享全局变量、对象身份和堆引用，可以等待子任务。后台线程分批执行局部数值运算、`AtomicInt64` 操作和全局变量、数组、元组及对象的标量读取。普通堆写入、读取新的堆引用、I/O 和异常清理由 VM 调度线程执行。复合更新可用 `std.sync.Mutex` 保护。`sharedInstructions()` 返回当前 VM 已完成的后台字节码指令数。
- 可复制的值包括标量、字符串、枚举、空引用、数组、元组、值结构体、类实例和捕获内容可复制的闭包。复制保留图中的共享引用和循环引用。类实例保留实际类型和字段值，复制时无需执行构造器。任务和生成器会导致传输错误。
- 顶层工作线程池同时使用 1 到 8 个宿主线程，待处理工作最多 32 项。`parallelMapOrdered` 按工作线程数分批处理输入。工作中可以调用 `spawn` 并等待子工作，整个运行实例最多同时执行 32 项嵌套工作。取消父工作会通知其未完成的子工作。
- `await` 收到返回值或工作抛出的异常。运行中的工作在字节码边界响应取消并执行清理，阻塞的宿主调用返回后才能响应。工作产生的标准输出在完成时写回调用方，取消的工作丢弃其缓冲输出。

## 跨 VM 通道和抢占

- `threading.openChannel(capacity)` 创建容量为 1 到 1024 的共享通道。将 `SharedChannel` 捕获进工作函数即可共享。用 `await threading.send(channel, value)` 发送，通过 `await threading.receive(channel)` 接收 `object`，再转换为需要的类型。消息在发送时复制，队列满时等待空位。
- 调用 `threading.close(channel)` 后，读方可取完已缓冲的消息，等待的发送方会收到关闭错误。未匹配的收发任务可取消。通道句柄可在启动工作时传递，消息正文中的通道句柄会导致传输错误。
- `AtomicInt64` 使用 `atomicInt64` 创建，通过 `load`、`store`、`compareExchange` 和 `fetchAdd` 操作。`fetchAdd` 返回更新前的值，并检查溢出。
- `threading.setTaskQuantum(n)` 给当前 VM 启用指令时间片。计算中的任务和生成器可在字节码边界让出执行权。设置为 `0` 恢复协作式调度。时间片启用期间，该 VM 中的新调用由解释器执行。

## 编译与测试

`xlang.standard_library` 会分别编译所有标准库模块，再运行覆盖源码导入、二进制模块链接、错误处理、子进程、本机 TCP/UDP 回环、通道、并行执行和任务取消的测试。启用 HTTP 时也会运行本机 HTTP 请求、取消及错误路径的测试。

```sh
ctest --test-dir build -C Debug -R xlang.standard_library --output-on-failure
```
## 异步文件与路径监听

- `readBytesAsync`、`writeBytesAsync`、`readTextAsync` 和 `writeTextAsync` 返回任务。异步写入在提交时复制字节。已排队的操作可以通过 `std.async.cancel` 取消。
- `FileReader` 提供 `readAsync` 和 `seekAsync`，`FileWriter` 提供 `writeAsync` 和 `flushAsync`。同一 VM 中，异步流操作与同步关闭按提交顺序执行。
- `foreach (change : fs.watch(path, intervalMilliseconds))` 读取路径的创建、修改和删除事件。监听在首次迭代时建立基线，按间隔检查指定路径的元数据。两次检查之间的多次变更可能合并为一次事件。
- `fs.openDirectoryWatcher(path)` 在 Windows、Linux 和 macOS 上监听目录直属条目。`watcher.poll()` 取出一批系统事件，重命名以旧路径删除、新路径创建表示。`foreach (change : fs.watchDirectory(path, intervalMilliseconds))` 在没有事件时异步等待，并在退出迭代时释放监听。`fs.directoryWatchAvailable()` 查询平台支持，直接打开的监听器用 `close()` 释放。macOS 的 FSEvents 可能合并同一路径的短时间变化，重命名根据处理事件时的路径状态分类。
- `fs.openFileWatcher(path)` 和 `fs.watchFileEvents(path, intervalMilliseconds)` 监听父目录中的单个文件名，支持目标文件后续创建或原子替换。事件中的路径沿用调用者传入的路径。父目录需在打开监听时存在。
- 给 `fs.openDirectoryWatcher(path, true)` 或 `fs.watchDirectory(path, intervalMilliseconds, true)` 传入 `true` 可监听整棵目录树。Linux 在收到新增或移入目录的通知后开始监听其子目录，并报告扫描到的新增条目。收到队列溢出错误时重新扫描目录并创建监听器。

## 日历

`std.time.DateTime` 保存公历日期、本地时分秒和毫秒，以及显式的 UTC 偏移分钟数。`fromUnixMilliseconds` 和 `toUnixMilliseconds` 在日期与有符号的 Unix 毫秒之间转换。`addDays` 保留一天内的时间与偏移，`daysInMonth` 和 `isLeapYear` 适用公历闰年规则。`weekday` 从周一的 1 到周日的 7。

`zonedFromUnixMilliseconds(timestamp, zone)` 按 IANA 时区名称转换瞬时，返回本地日历时间、Unix 毫秒和精确到秒的 UTC 偏移。`zonedFromLocal(local, zone)` 将 `LocalDateTime` 转换为瞬时，并报告夏令时造成的重复或不存在的本地时间。重复时间可传入 `LocalTimeChoice.Earlier` 或 `LocalTimeChoice.Later` 选择，跳过的本地时间会抛出异常。`timeZonesAvailable()` 查询宿主时区数据库，UTC 转换始终可用。

## 子进程管道

`std.processing.capture(executable, arguments, standardInput)` 通过标准输入管道发送字节，并分别读取标准输出和标准错误。进程退出后返回 `ProcessResult`，其中包含退出码和两个字节数组。`captureAsync` 在独立 worker 中执行同一操作。每条输出流最多捕获 1 MiB。

`std.processing.spawn(executable, arguments)` 启动子进程并立即返回 `ChildProcess`。用 `await child.writeInput(bytes)` 写入标准输入，完成后用 `child.closeInput()` 发送 EOF。通过 `await child.readOutput(maximum)` 和 `await child.readError(maximum)` 分段读取标准输出和标准错误，收到空数组表示对应管道结束。三个方向可同时等待，每个方向允许一个未完成操作。`await child.wait()` 返回退出码，`child.terminate()` 请求停止尚未退出的进程。使用 `child.close()` 释放管道，并回收仍在运行的子进程。
