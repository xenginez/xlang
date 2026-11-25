# xlang 示例

按编号学习。01–20 从基本语法逐步过渡到并发、网络与热重载。21–40 练习算法、类型系统、运行时和跨模块调用。最后的多文件项目把数据读取、并行处理和二进制库依赖放在同一个应用中。

## 运行方式

按工程说明构建 `xc`、`xb` 和 `x`，然后从仓库根目录编译和运行示例。以下命令适用于 Windows Debug 构建，可替换示例名运行大部分编号用例。20 和 39 的构建命令见下文。 [工程构建说明](../README.md#构建并运行)

```powershell
New-Item -ItemType Directory -Path build/examples -Force | Out-Null
$xc = ".\build\src\xc\Debug\xc.exe"
$x = ".\build\src\x\Debug\x.exe"
& $xc examples/01_greeting.x -o build/examples/01_greeting.xmod
& $x run build/examples/01_greeting.xmod
```

| 示例 | 练习内容 | 关键输出 |
| --- | --- | --- |
| [01 问候](01_greeting.x) | 常量、字符串插值和标准输出 | `Hello, Ada!` |
| [02 数值](02_numbers.x) | 整数位宽和显式数值转换 | `Total in dollars: 37.5` |
| [03 条件](03_conditions.x) | `if`、`else if` 和变量更新 | `Score 86: grade B` |
| [04 循环](04_loops.x) | 整数区间、`foreach` 和 `continue` | `Sum of even numbers from 1 to 10: 30` |
| [05 函数](05_functions.x) | 有参数及返回值的函数、`while` 和递归 | `gcd(84, 63) = 21`、`5! = 120` |
| [06 数组](06_arrays.x) | 索引更新、引用别名和带索引遍历 | `Total of 4 scores: 34` |
| [07 结构体与元组](07_structs_and_tuples.x) | 按值传参、多返回值和元组解构 | `Original: (2, 3)`、`Translated: (7, 2)` |
| [08 枚举与匹配](08_enums_and_matching.x) | 枚举、`switch` 和带守卫的 `match` | `Order: shipped`、`3 kg parcel: standard` |
| [09 模块](09_modules.x) | 相对源码导入、命名空间和公开函数 | `Area: 42`、`Perimeter: 26` |
| [10 泛型](10_generics.x) | 泛型函数、类型推断和显式类型实参 | `First number: 42`、`First name: guest` |
| [11 类与接口](11_classes_and_interfaces.x) | 构造器、继承、重写和接口分派 | `Weekday: 30`、`Weekend: 42` |
| [12 闭包](12_closures.x) | 按值捕获、返回函数和高阶函数 | `Add three twice to 10: 16` |
| [13 异常与清理](13_exceptions_and_cleanup.x) | `throw`、类型化 `catch`、`finally` 和 `defer` | 先退出预订作用域，再捕获错误并结束尝试 |
| [14 生成器](14_generators.x) | 惰性 `yield` 和循环提前退出后的清理 | 依次产生 `2`、`4`、`6`，随后关闭生成器 |
| [15 JSON 和 UTF-8](15_json_and_utf8.x) | 读取嵌套 JSON、统计 Unicode 标量并序列化 | `Title: 你好 (2 Unicode scalars)` |
| [16 文件流](16_file_streams.x) | 分段写入、定位读取和资源清理 | `hello stream` |
| [17 异步通道](17_async_channel.x) | 协程、有界通道和等待生产任务 | 依次收到 `red`、`green`、`blue` |
| [18 并行映射](18_parallel_map.x) | 工作线程、可复制捕获值和有序结果 | `5 -> 10`、`2 -> 4`、`7 -> 14`、`3 -> 6` |
| [19 TCP 回环](19_tcp_loopback.x) | 异步监听和建连、按长度收包和应答 | `Server replied: pong` |
| [20 热重载](20_hot_reload.x) | 兼容模块替换、代码更新和状态保留 | `Before reload: 1`、`After reload: 42` |

## 进阶示例

| 示例 | 练习内容 | 关键输出 |
| --- | --- | --- |
| [21 位打包](21_packed_header.x) | 校验位宽，用掩码和移位编解码字段 | `Packed word: 45356` |
| [22 不规则网格](22_ragged_grid.x) | 搜索长度不同的数组行，用标签跳出嵌套循环 | `First 42 at row 2, column 1` |
| [23 归并排序](23_merge_sort.x) | 递归分治、半开区间和共享辅助数组 | `-2, 0, 3, 7, 7, 8` |
| [24 最短路径](24_shortest_path.x) | 队列广度优先搜索、前驱回溯和不可达节点 | `Shortest path: 0 -> 1 -> 3 -> 5` |
| [25 状态机](25_state_machine.x) | 枚举、嵌套元组模式和带守卫的状态转换 | `started`、`failed with code 9`、`finished` |
| [26 泛型约束](26_constrained_generics.x) | 在同一泛型参数上约束两个接口 | `Winner: Cedar (42)` |
| [27 运算符重载](27_operator_overloads.x) | 为时长类定义加、减和比较 | `Total seconds: 135` |
| [28 动态值](28_dynamic_values.x) | 用 `is`、`as`、`cast` 和 `typeof` 处理混合类型 | `updated count=7`、`other type=null` |
| [29 日志汇总](29_log_analysis.x) | 正则校验、文本分割和有序字典聚合 | `WARN: 2`、`Malformed: 1` |
| [30 生成器管线](30_generator_pipeline.x) | 串接两个生成器，提前停止后回收上游资源 | `Accepted: 14`、`Accepted: 17`、`Reader closed` |
| [31 异步文件](31_async_files.x) | 等待多个写入，再并发提交读取并按顺序消费结果 | `async files` |
| [32 任务取消](32_task_cancellation.x) | 等待启动信号，取消任务并执行清理 | `Worker cleanup ran`、`Supervisor received: task cancelled` |
| [33 信号量](33_semaphore_pool.x) | 限制同时持有许可的任务数，汇总任务结果 | `Peak running jobs: 2`、`Sum of squares: 54` |
| [34 任务抢占](34_task_preemption.x) | 用时间片让观察任务在计算循环完成前运行 | `Observer ran during compute: true` |
| [35 跨 VM 通信](35_worker_mailboxes.x) | 验证消息快照、独立 VM 和共享原子计数 | `Worker snapshot sum: 42`、`Caller first value: 100` |
| [36 UDP 请求应答](36_udp_request_reply.x) | 异步收发数据报，按发送者地址回包并验证来源 | `UDP reply: ready` |
| [37 本地 HTTP](37_local_http.x) | 读取有限长请求头，发送 JSON 并用 HTTP 客户端解析 | `HTTP 200: ready` |
| [38 原生聚合](38_native_aggregates.x) | 在同一程序中使用数组全局变量、递归和结构体返回值 | `Total: 42 from 3 readings` |
| [39 二进制模块契约](39_binary_contracts.x) | 通过版本化本地包导入公开结构体、函数和常量 | `Total: 42`、`Free shipping from: 50` |
| [40 GC 可达性](40_gc_reachability.x) | 创建不可达引用环并施加分配压力，验证闭包中的可达环及引用身份 | `Reachable cycle still returns: 42` |

16 和 31 需要可写的当前工作目录，会清理各自创建的文件和目录。19、36 和 37 使用本机回环地址与系统分配的端口。37 的请求流程需要 `XLANG_ENABLE_HTTP=ON`，基础构建会输出 `HTTP backend unavailable`。38 可在启用 LLVM 的构建中用 `x run --jit-only` 或 `xc --aot` 运行和编译。

## 运行热重载示例

将入口和替换模块编译到同一目录。首次调用把全局值增加到 `1`，重载后的函数再增加 `41`。第二版的初始化器写着 `99`，可以通过输出确认运行中的全局值被保留。

```powershell
& $xc examples/support/hot_reload_next.x -o build/examples/20_hot_reload_next.xmod
& $xc examples/20_hot_reload.x -o build/examples/20_hot_reload.xmod
& $x run build/examples/20_hot_reload.xmod
```

## 构建二进制模块契约示例

`xb` 先构建 `catalog` 库，再链接引用该库公开类型和函数的应用。

```powershell
$xb = ".\build\src\xb\Debug\xb.exe"
& $xb build examples/39_binary_contracts.xproj
& $x run build/examples/39_binary_contracts.xmod
```

## 多文件项目

传感器遥测报告项目异步读取温度数据，并行判断告警，再通过版本化本地统计库按传感器汇总，最后输出 JSON。项目提供完整源码、构建清单和样例数据。 [项目说明与运行命令](telemetry_report/README.md)
