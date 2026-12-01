# xlang 标准库设计

标准库以普通 xlang 模块提供。公共 API 使用语言已有的泛型、结构体、数组和 `task<T>`。集合、协议和任务组合优先用 xlang 实现。文件、套接字、时钟、进程等宿主能力由虚拟机提供。模块和可用函数见 [标准库 API](../lib/README.md)。

## 模块职责

| 模块 | 职责 |
| --- | --- |
| `std.io`、`std.fmt` | 标准输入输出、文本缓冲和格式化 |
| `std.text`、`std.encoding`、`std.json`、`std.regex` | 字符串处理、文本与字节转换、结构化数据和模式匹配 |
| `std.numeric`、`std.container` | 数值工具和通用容器 |
| `std.fs`、`std.os`、`std.processing`、`std.time` | 文件路径和目录、宿主环境、进程、墙钟与单调时钟 |
| `std.async`、`std.sync`、`std.concurrent`、`std.threading` | 异步操作与取消、协作式同步和任务组合，以及宿主工作线程上的并行执行 |
| `std.net` | 主机名解析、IP 端点、TCP 流和 UDP 数据报 |
| `std.http` | HTTP/HTTPS 客户端、流式 HTTP/1.1 服务端及 WebSocket 客户端和服务端 |
| `std.http2`、`std.http3` | HTTP/2 和 HTTP/3 多路复用服务端 |

## 公共接口约定

- 文本用 `string`，二进制数据用 `byte[]`。调用者用 `std.encoding` 显式完成 UTF-8 转换。UDP 用 `Datagram` 保留消息边界和来源，TCP 用接收字节数和空数组表达部分读取与流结束。
- 有资源生命周期的对象提供显式 `close()`。在持有资源的作用域内可用 `defer` 释放。可恢复的宿主错误通过字符串异常传递，异步调用的错误可在 `await` 处处理。
- 同步调用供简单程序使用。异步操作返回 `task<T>`，等待期间由调度器运行其他就绪任务。有界通道用容量表达背压，关闭后读方可以取完缓冲中的数据。
- 时间戳用于记录发生时间，操作耗时和截止时间用单调时钟。套接字操作按开始时的超时设置计算截止时间。

## 传输

`std.http` 的 HTTP 和 HTTPS 客户端共用请求与响应模型，由 libcurl 处理协议和证书校验。流式 HTTP 和文件 API 支持分段读写。WebSocket 使用独立的连接和消息类型，支持分片读取和 `permessage-deflate` 压缩协商。HTTP/2 服务端支持明文和 TLS，HTTP/3 服务端使用 QUIC 和 TLS。

## 并行执行

`std.threading.spawn` 将函数交给宿主工作线程池，返回可在调用方等待的任务。每项工作拥有独立的虚拟机、全局状态和 GC 堆。模块字节码在各虚拟机之间共享，捕获值、返回值和可复制的异常在虚拟机之间传递。复制保留同一数据图内的数组别名。

`std.threading.spawnShared` 在同一个 VM 中创建任务，工作线程可执行部分计算和原子操作，普通堆写入和 I/O 由 VM 调度线程执行。

`std.concurrent.parallelMapOrdered` 按工作线程数分批处理输入，结果与输入顺序一致。宿主线程优先处理自己的队列，队列空闲时从其他队列取任务。

`std.threading.SharedChannel` 跨虚拟机传递消息，`AtomicInt64` 跨虚拟机共享原子整数。原有协作式通道仍可在单个虚拟机中直接传递类实例。可用 `setTaskQuantum` 在当前虚拟机启用指令时间片。
