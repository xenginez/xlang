<p align="center">
  <img src="docs/assets/xlang-logo.png" width="140" alt="xlang logo">
</p>

<h1 align="center">xlang</h1>

<p align="center">
  静态类型、编译为字节码、可渐进编译为原生代码的编程语言。
</p>

<p align="center">
  <a href="#快速开始">快速开始</a> ·
  <a href="#命令行工具">命令行工具</a> ·
  <a href="examples/README.md">示例</a> ·
  <a href="lib/README.md">标准库</a> ·
  <a href="plugins/vscode/README.md">VS Code 扩展</a>
</p>

> **当前版本：0.0.1（初始发布）**
> 这是 xlang 的第一个公开版本，语言语义、标准库 API 与模块格式仍可能变化。
> 本版在 Windows x64（Visual Studio 2022）上完成构建与测试验证。

## 概述

xlang 是一门面向应用开发的静态类型语言。源码由 `xc` 编译为字节码模块 `.xmod`，由栈式虚拟机 `x` 执行；启用 LLVM 后，同一份源码还可以通过 JIT 加速执行，或编译成可交给系统链接器的原生对象。

语言在编译期检查类型、泛型、接口与模块契约，同时保留 `object` 动态值和运行时类型检查这类灵活能力。标准库以内置的 xlang 模块提供文件、进程、时钟、套接字、HTTP、协程与并行执行等宿主能力，C 库可以通过 FFI 直接调用。

## 核心特性

**语言**

- 静态类型与类型推断，9 种整数宽度、3 种浮点宽度，显式 `cast<T>` 做数值转换
- 函数、重载、泛型函数与类型约束、类型别名、多返回值与元组解构
- 结构体（按值语义）、类（单继承、`virtual`/`override`、`abstract`、`final`）、接口与多接口实现
- 枚举、`switch`、带守卫的 `match` 模式匹配
- 闭包与函数值、`object` 动态值（`is`/`as`/`cast`/`typeof`）
- 异常（类型化 `catch`、`finally`）、`defer`、作用域清理
- 运算符重载、线程局部全局变量、字符串插值

**并发与运行时**

- `async`/`await`、`task<T>`、协作式调度器、任务取消
- 同步与异步生成器，`foreach` 惰性迭代
- 有界通道、`Mutex`/`Semaphore`/`CountDownLatch`、`parallelMapOrdered`
- 独立 VM 的工作线程、跨 VM 消息与共享原子整数
- 分代压缩式 GC，Windows/Linux/macOS 原生目录事件的文件监视

**模块与工程**

- `.xmod` 二进制库，支持版本约束、跨模块导出结构体/类/接口/枚举/泛型模板
- 相对路径导入、远程源码与远程库导入（需 `XLANG_ENABLE_HTTP`）
- `xb` 项目文件与依赖管理：本地路径、Git 标签/提交、模块摘要锁文件
- 编译指纹复用，未变化项目跳过类型检查与代码生成
- `std.runtime.reload` 热重载，保留全局变量与已有对象

**工具链**

- `xc` 编译器、`x` 运行器、`xb` 项目构建、`xd` 反汇编/指令追踪/调试器、`xf` 格式化、`xl` 语言服务器
- VS Code 扩展：语法高亮、语义诊断、补全、跳转、引用、重命名、格式化与 F5 源码调试
- 可选 LLVM JIT/AOT 与 C ABI 互操作

## 快速开始

### 环境要求

- CMake 3.14 或更新版本
- 支持 C++20 的编译器：Visual Studio 2022（MSVC）、GCC 11+ 或 Clang 14+
- Git（用于获取子模块）

Windows x64 是当前验证平台。Linux 与 macOS 的构建与运行时路径已实现，但未包含在本版的发布验证中。

### 获取源码

```powershell
git clone https://github.com/xenginez/xlang.git
cd xlang
git submodule update --init 3rd/CLI11 3rd/zlib 3rd/toml11
```

基础构建只需要 CLI11、zlib 和 toml11。启用 JIT、AOT 或内置 LLVM 时再初始化体积较大的 LLVM 子模块：

```powershell
git submodule update --init 3rd/llvm-project
```

### 构建

Windows（Visual Studio 生成器）：

```powershell
cmake -S . -B build
cmake --build build --config Release
```

Linux / macOS：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

生成的可执行文件位于：

| 平台 | 路径 |
| --- | --- |
| Windows | `build/src/<工具>/Release/<工具>.exe` |
| Linux / macOS | `build/src/<工具>/<工具>` |

`<工具>` 为 `x`、`xc`、`xb`、`xd`、`xf`、`xl`。

### 第一个程序

创建 `hello.x`：

```x
import "std.io" as io;

namespace hello {
	func main() -> int32 {
		io.println("Hello, xlang!");
		return 0;
	}
}
```

编译并运行：

```powershell
.\build\src\xc\Release\xc.exe examples\hello.x -o build\hello.xmod
.\build\src\x\Release\x.exe run build\hello.xmod
# Hello, xlang!
```

`xc --check source.x` 只做检查不写产物；省略 `-o` 时在源文件旁生成同名 `.xmod`。入口函数不接收参数，可返回 `int32`（进程退出码）或 `void`（退出码 0）。

### 运行测试

```powershell
ctest --test-dir build -C Release --output-on-failure
```

测试覆盖端到端编译执行、模块链接、项目构建、标准库、格式化、反汇编、指令追踪、调试器与语言服务器。可选特性的测试随对应构建选项启用。

## 语言速览

```x
import "std.io" as io;

interface Priced {
	func total() -> int32;
}

class Ticket : Priced {
	var price: int32;

	construct(price: int32) {
		this.price = price;
	}

	public func virtual total() -> int32 {
		return this.price;
	}
}

class WeekendTicket : Ticket {
	var surcharge: int32;

	construct(price: int32, surcharge: int32) {
		super(price);
		this.surcharge = surcharge;
	}

	public func override total() -> int32 {
		return base.total() + this.surcharge;
	}
}

func main() {
	var tickets: Priced[] = [Ticket(30), WeekendTicket(30, 12)];
	var sum = 0;
	foreach (ticket : tickets) {
		sum += ticket.total();
	}
	io.println($"Total: {sum}");
}
```

输出：

```text
Total: 72
```

并发代码使用同样的语法，`async` 函数返回 `task<T>`，调度器在等待期间继续执行其他任务：

```x
import "std.concurrent" as concurrent;
import "std.io" as io;

func async produce(channel: concurrent.Channel<string>) {
	defer { channel.close(); }
	foreach (message : ["red", "green", "blue"]) {
		await channel.send(message);
	}
}

func async main() {
	var channel = concurrent.Channel<string>(1);
	var producer = produce(channel);
	foreach (index : 1..=3) {
		var message = await channel.receive();
		io.println($"{index}: {message}");
	}
	await producer;
}
```

语法以 `func`、半角标点和制表符缩进书写；`xf` 可以统一格式，`xf --check` 在需要格式化时返回 1。

## 项目与依赖

`xb` 读取 TOML 项目文件，编译 `.xmod` 并处理依赖：

```toml
[project]
name = "telemetry-report"
version = "1.0.0"

[build]
output = "../../build/examples/telemetry/telemetry_report.xmod"

[dependencies]
metrics = { path = "metrics/xlang.xproj", version = "1.0.0" }
```

```powershell
xb build examples\telemetry_report\xlang.xproj
xb check examples\telemetry_report\xlang.xproj   # 只检查
```

> 本节及后文的 `xb`、`xd`、`xf`、`xl` 均指构建目录中的对应可执行文件，例如 `.\build\src\xb\Release\xb.exe`；也可以把 `build\src\<工具>\Release` 加入 `PATH`。

- `sources` 默认 `src`，`root` 相对于 `sources`，`output` 默认 `build/<name>.xmod`
- `[build] type` 可取 `executable`、`module` 或 `library`；库项目省略 `entry`
- 本地依赖用 `path`；远程依赖可用 `git` + `tag`/`rev`，或 `url` 指向远程库
- `xb build --write-lock` 生成 `project.xlock`，`--locked` 要求锁文件完全匹配依赖
- 省略 `tag` 和 `rev` 并给出语义版本区间时，从仓库标签中选择满足约束的最高版本

源码中的导入写作 `import "math", type=package as math;`（包依赖）或 `import "./helper.x" as helper;`（相对源码）。

## 命令行工具

| 工具 | 用途 | 典型命令 |
| --- | --- | --- |
| `x` | 运行编译后的模块 | `x run app.xmod`、`x run --jit app.xmod` |
| `xc` | 编译单个源码文件及其本地依赖 | `xc source.x -o app.xmod`、`xc --check source.x`、`xc --library lib.x` |
| `xb` | 按项目文件构建、检查依赖 | `xb build app.xproj`、`xb check app.xproj` |
| `xd` | 反汇编、指令追踪、源码调试 | `xd disasm app.xmod`、`xd trace app.xmod`、`xd debug app.xmod` |
| `xf` | 格式化源码 | `xf --write source.x`、`xf --check source.x` |
| `xl` | 语言服务器（LSP，`--stdio`） | `xl --stdio` |

调试时先用 `xc --debug source.x` 生成带源码位置的模块，再执行 `xd debug app.xmod`，可设置行断点与函数入口断点、单步、查看调用栈和局部变量。`x run --jit` 需要以 `XLANG_ENABLE_JIT=ON` 构建，默认运行为解释执行。

## 标准库

标准库以 xlang 源码模块提供，位于 `lib/`，用 `import "std.<模块>" as 别名;` 导入。编译器只把用到的模块编入产物。

| 分类 | 模块 | 内容 |
| --- | --- | --- |
| 基础 | `std.io`、`std.fmt`、`std.text`、`std.encoding` | 标准输入输出、文本缓冲、格式化、字符串处理、UTF-8 与字节转换 |
| 数据 | `std.json`、`std.regex`、`std.container`、`std.numeric` | JSON 解析与序列化、正则、`List`/`Stack`/`Queue`/`StringMap`、数学函数 |
| 系统 | `std.fs`、`std.os`、`std.processing`、`std.time` | 文件与目录、分段文件流、平台信息、子进程、时钟与异步休眠 |
| 并发 | `std.async`、`std.sync`、`std.concurrent`、`std.threading` | 异步 IO 与取消、锁与信号量、通道与任务组合、工作线程与共享原子 |
| 网络 | `std.net` | 主机名解析、TCP、UDP、TLS 客户端与 TLS 服务端 |
| 协议 | `std.http`、`std.http2`、`std.http3` | HTTP/HTTPS 客户端、HTTP/1.1 与 WebSocket 服务端、HTTP/2 与 HTTP/3 服务端 |
| 运行时 | `std.runtime`、`std.ffi` | 热重载、GC 指标、C 回调注册与释放 |

完整 API 与语义说明见 [标准库 API](lib/README.md) 和 [标准库设计](docs/lib.md)。

## 可选构建选项

默认构建只包含解释器与无外部依赖的标准库。以下功能需要显式开启，并依赖相应第三方库：

| CMake 选项 | 默认 | 需要 | 作用 |
| --- | --- | --- | --- |
| `XLANG_ENABLE_HTTP` | OFF | libcurl ≥ 7.85（HTTPS、异步 DNS） | HTTP/HTTPS 客户端、TLS 客户端、HTTP/1.1 服务端、WebSocket、远程源码导入 |
| `XLANG_ENABLE_TLS_SERVER` | OFF | OpenSSL ≥ 3.0 | TLS 监听、HTTPS/WSS 服务端 |
| `XLANG_ENABLE_HTTP2` | OFF | nghttp2 ≥ 1.61 | HTTP/2 多路复用服务端 |
| `XLANG_ENABLE_HTTP3` | OFF | OpenSSL ≥ 3.5、nghttp3 ≥ 1.12 | HTTP/3（QUIC）服务端 |
| `XLANG_ENABLE_FFI` | OFF | libffi | 调用 C 动态库、C 回调、静态库注册 |
| `XLANG_ENABLE_C_HEADERS` | OFF | libclang | 直接按 C 头文件声明导入原生函数 |
| `XLANG_ENABLE_JIT` | OFF | LLVM 21 | 首次调用时编译支持的函数为机器码 |
| `XLANG_ENABLE_AOT` | 随 JIT | LLVM 21 | 生成原生对象文件，可交系统链接器 |
| `XLANG_ENABLE_LLVM` | OFF | `3rd/llvm-project` 子模块 | 随源码构建内置 LLVM 工具链 |

curl、nghttp2 和 nghttp3 会在启用对应选项时自动获取：CMake 先查找系统安装，找不到且 `XLANG_FETCH_DEPENDENCIES=ON`（默认）时用 FetchContent 下载固定标签（curl 8.24.0、nghttp2 1.71.0、nghttp3 1.19.0）的源码，并随工程一起构建，不需要手动安装，也不需要把源码放进 `3rd/`。可用 `XLANG_CURL_VERSION`、`XLANG_NGHTTP2_VERSION`、`XLANG_NGHTTP3_VERSION` 覆盖标签；`-DXLANG_FETCH_DEPENDENCIES=OFF` 则只接受系统依赖。

OpenSSL、libffi 和 libclang 仍需自行安装：OpenSSL 使用自己的 Perl Configure 脚本（Windows 还需 NASM），libffi 只提供 autotools 构建，libclang 属于 `llvm-project` 子模块。Windows 上可用 vcpkg 安装 `openssl`、`libffi`，并通过 `CMAKE_PREFIX_PATH` 指向安装目录。

用 `CMAKE_PREFIX_PATH` 指定系统库的安装位置：

```powershell
cmake -S . -B build -DXLANG_ENABLE_HTTP=ON -DXLANG_ENABLE_FFI=ON -DXLANG_ENABLE_JIT=ON
```

使用动态链接的 LLVM 或 libffi 时，Windows 上需把对应 DLL 目录加入 `PATH`。启用 `XLANG_ENABLE_JIT` 或 `XLANG_ENABLE_AOT` 需要 LLVM 21 的 C API：要么安装 LLVM 后用 `CMAKE_PREFIX_PATH` 指向它，要么用 `-DXLANG_ENABLE_LLVM=ON` 随工程构建 `3rd/llvm-project` 子模块。

AOT 生成的原生对象可用系统链接器产出独立可执行文件：

```powershell
.\build\src\xc\Release\xc.exe --aot source.x -o app.obj
cl app.obj
```

原生后端覆盖标量、字符串、聚合类型、类与接口、闭包、异常和协程；解释器专用指令会自动回退到解释执行，`--jit-only` 则要求入口及其调用链全部编译成功。使用 `async`/`await` 的 AOT 产物需要链接 `xlang_native_tasks` 静态库，Unix 上使用 `std.numeric` 数学函数时需要额外链接 `-lm`。

加上 `--with-vm` 可以生成混入字节码的混合对象，再把该对象与 CMake 目标 `xlang_vm_aot` 链接，即可得到自带 VM、可执行文件 I/O 与协程的可执行文件：

```powershell
.\build\src\xc\Release\xc.exe --aot --with-vm source.x -o app.obj
```

## 编辑器与调试

语言服务器 `xl --stdio` 提供词法、语法与语义诊断（支持拉取和推送两种模式）、F12 跳转、类型定义、引用查找、悬停签名、参数与类型提示、补全、文档大纲、工作区符号、折叠、选区扩展、语义高亮和引用格式化。引用索引会扫描工作区内的 `.x` 文件，包括未打开的文件；跨文件重命名支持模块和命名空间中的函数、全局变量与具名类型。

VS Code 扩展位于 `plugins/vscode/`，可安装 `xlang-vscode-<版本>.vsix`，或在 [扩展说明](plugins/vscode/README.md) 中查看开发与配置方式。扩展通过 `xlang.xlPath`、`xlang.xcPath`、`xlang.xdPath` 指定工具路径，未配置时自动查找安装目录、`PATH` 与工作区构建产物。

## Windows 安装包

安装包为当前用户安装 `x`、`xb`、`xc`、`xd`、`xf`、`xl` 和标准库，并把 `bin` 加入用户 `PATH`：

```powershell
msiexec.exe /i .\build\xlang-tools-0.0.1-windows-x64.msi /qn INSTALLFOLDER="D:\Developer Tools\xlang"
```

安装后标准库位于 `<安装目录>\lib\xlang`。从一个非默认位置移动安装时，可用 `XLANG_STDLIB_DIR` 指向标准库目录。生成安装包的步骤见 [Windows 安装包说明](packaging/windows/README.md)。

## 目录结构

```text
xlang/
├── src/             编译器、虚拟机、标准库运行时与各工具
│   ├── frontend/    词法、语法、语义分析与 HIR/MIR 生成
│   ├── backend/     字节码生成、逃逸分析
│   ├── runtime/     解释器、JIT、GC、FFI、并行与标准库原生实现
│   ├── common/      模块格式、接口、摘要、版本与文档模型
│   └── x/ xc/ xb/ xd/ xf/ xl/   各命令行工具
├── lib/             标准库 xlang 模块
├── examples/        40 个编号示例与多文件项目
├── tests/           端到端、模块、标准库与工具测试
├── docs/            设计文档与图片资源
├── packaging/       Windows MSI 打包
├── plugins/vscode/  VS Code 扩展
└── 3rd/             zlib、CLI11、toml11、LLVM 子模块
```

## 示例与文档

| 内容 | 位置 |
| --- | --- |
| 从语法到并发的 40 个编号示例 | [examples/README.md](examples/README.md) |
| 多文件项目：异步读取、并行告警、版本化本地库 | [examples/telemetry_report/README.md](examples/telemetry_report/README.md) |
| 标准库 API 与行为约定 | [lib/README.md](lib/README.md) |
| 标准库模块划分 | [docs/lib.md](docs/lib.md) |
| VS Code 扩展与调试配置 | [plugins/vscode/README.md](plugins/vscode/README.md) |
| Windows 安装包构建 | [packaging/windows/README.md](packaging/windows/README.md) |

## 版本与兼容性

- 当前版本为 **0.0.1**，是面向早期使用者的初始发布
- 字节码模块格式版本为 1；同一大版本内 `xc` 生成的模块可由 `x` 读取
- 语言语法与标准库 API 在 1.0 之前仍可能调整，升级时请重新编译全部 `.xmod`
- 本版在 Windows x64 + Visual Studio 2022 上通过完整测试；Linux 与 macOS 支持已实现但未经本版验证
- 默认构建不包含 FFI、JIT/AOT 与 HTTP 系列特性，需要按上表显式开启

问题与建议请提交到 [GitHub Issues](https://github.com/xenginez/xlang/issues)。

## 许可证

本项目使用 [MIT 许可证](LICENSE)。`3rd/` 下的第三方组件遵循各自许可证：zlib、CLI11、toml11 与 LLVM。
