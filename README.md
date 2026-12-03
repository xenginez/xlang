# xlang

## 构建并运行

当前版本可以编译 `.x` 入口文件及其本地源码依赖，并用栈式虚拟机执行生成的 `.xmod` 模块。
以下是在 Windows 上使用 Visual Studio 生成器的命令。

```powershell
git submodule update --init 3rd/CLI11 3rd/zlib 3rd/toml11
cmake -S . -B build
cmake --build build --config Debug
.\build\src\xc\Debug\xc.exe examples/hello.x -o build/hello.xmod
.\build\src\x\Debug\x.exe run build/hello.xmod
ctest --test-dir build -C Debug --output-on-failure
```

也可以通过 [Windows 安装包](packaging/windows/README.md) 安装命令行工具，供终端和 VS Code 使用。

示例会输出 `Hello, xlang!`。`xc --check source.x` 只检查源码，省略 `-o` 时会在源文件旁写入同名的 `.xmod`。编译器优先选入口文件顶层的 `main`，也接受其中唯一一个位于命名空间内的 `main`。入口不接收参数，可返回 `int32`（进程退出码）或 `void`（退出码为 0）。

`xb build app.xproj` 读取 TOML 项目文件并编译 `.xmod`。`xb check app.xproj` 只检查，省略项目路径时读取当前目录的 `xlang.xproj`。路径相对于项目文件，`root` 相对于 `sources`。`entry` 可指定入口函数的全名，也可通过 `xc --entry app.start` 直接指定。

```toml
[project]
name = "hello"
version = "0.1.0"
sources = "src"
root = "main.x"
entry = "app.start"

[build]
type = "executable"
output = "build/hello.xmod"
```

`sources` 默认是 `src`，`output` 默认为 `build/<name>.xmod`。`executable` 和 `module` 都生成可由 `x run` 启动的模块，入口源码默认为 `main.x`。`library` 生成库模块，入口源码默认为 `lib.x`，库项目省略 `entry`。

本地依赖可写成 `[dependencies]` 下的 `math = { path = "../math/math.xproj", version = "1.2.3" }`，源码用 `import "math", type=package as math;` 导入。`xb` 会先编译依赖库，共用的项目只编译一次。也可直接依赖预编译的 `.xmod` 库。`version` 可选，用于精确匹配 `.xproj` 的 `project.version`。

构建 `xb` 时检测到 Git 后，项目依赖也可写成 `math = { git = "https://example.com/math.git", tag = "v1.2.3", version = "1.2.3" }`。可用完整的 `rev` 固定提交，也可同时写 `tag` 和 `rev` 来校验标签指向。`manifest` 默认为仓库根目录的 `xlang.xproj`。检出的仓库缓存在项目输出目录下的 `.xlang-git`，构建的库与应用按相对路径一起发布。

省略 `tag` 和 `rev` 并指定 `version = ">=1.2.0,<2.0.0"` 时，构建从 Git 仓库的语义版本标签中选择满足约束的最高版本。标签可带 `v` 前缀，对应项目的 `project.version` 须与标签版本一致。锁定构建直接使用记录的提交。

`xb build --write-lock project.xproj` 在构建成功后生成同目录的 `project.xlock`。锁文件记录 Git 提交、远程源码和模块的内容摘要，以及预编译模块及其传递依赖的内容摘要。远程位置在锁文件中用摘要标识。`xb build --locked project.xproj` 和 `xb check --locked project.xproj` 要求锁文件完整匹配已解析的依赖，Git 标签移动后仍使用锁定的提交。工作区内源码可继续编辑。

`xb check` 在内存中编译整条本地依赖链。`xb build` 在编译检查通过后写出产物，各模块的导入路径相对于模块的输出目录。发布时可以将应用和库输出到同一棵目录树，再按原布局一起复制。

`xc` 和 `xb build` 会复用指纹匹配的已有 `.xmod`，保留其修改时间。编译器仍解析源码以发现导入，按项目对源码、库依赖和编译选项做内容校验，跳过未变化项目的类型检查和代码生成。删除产物后会完整重编译。

用 `XLANG_ENABLE_AOT=ON` 和 LLVM 21 构建后，`xc --aot source.x` 生成主机的原生对象文件，Windows 扩展名为 `.obj`，其他平台为 `.o`。可使用 Visual Studio 开发者命令行中的 `cl source.obj` 或 `cc source.o -o app` 链接生成可执行文件。当前 AOT 支持 `bool`、所有整数和浮点类型、字符串的拼接与比较，以及这些类型的全局变量、控制流和直接调用。全局变量按源码依赖和声明顺序初始化。入口接受零个参数，返回 `int32` 或 `void`。运行时算术错误、读取尚未初始化的全局变量或超过原生调用栈上限会以退出码 1 结束。

AOT 可链接预编译的 `.xmod` 库及其传递依赖。编译器在构建时解析相对导入，并将依赖初始化和调用代码编入产物。生成的原生程序可以独立于这些模块文件运行。

`xb build --aot project.xproj` 按项目文件选择入口、版本约束和依赖。编译器在内存中链接项目依赖，直接在配置的输出路径生成 `.obj` 或 `.o`，可交给系统链接器生成可执行程序。

`xc --aot source.x --target x86_64-unknown-linux-gnu` 和 `xb build --aot project.xproj --target x86_64-unknown-linux-gnu` 可生成其他平台的原生对象。显式目标同时决定源文件的 `arch`、`platform` 导入筛选、C 头文件 ABI 和原生对象的默认扩展名。目标架构需要 64 位指针和对应的 LLVM 后端，链接需要目标平台的工具链和库。

使用 `xc --aot --with-vm source.x` 或 `xb build --aot --with-vm project.xproj` 生成混合 AOT 对象。对象内嵌完成链接的字节码，并预编译可独立执行的标量数值函数。将生成的对象与 CMake 目标 `xlang_vm_aot` 链接，得到包含 VM 的可执行文件。VM 直接读取内嵌模块并运行文件 I/O、协程等操作。启用的可选原生库按运行时构建方式部署，LLVM 用在生成原生对象的构建阶段。

```cmake
set_source_files_properties(app.obj PROPERTIES EXTERNAL_OBJECT TRUE)
add_executable(app app.obj)
set_target_properties(app PROPERTIES LINKER_LANGUAGE CXX)
target_link_libraries(app PRIVATE xlang_vm_aot)
```

在定义 `xlang_vm_aot` 的同一 CMake 构建中链接上述目标。其他平台使用生成的 `.o`。C 动态库路径相对于最终可执行文件解析。

AOT 和 JIT 支持 `std.io.print` 与 `std.io.println`。JIT 在原生调用成功时提交缓冲的输出，触发解释器回退时会在解释执行中输出一次。

`std.numeric` 的 `sqrt`、`pow`、`floor`、`ceil`、`round`、`exp` 和 `log` 也可在原生代码中执行，有限值域检查仍会抛出可捕获的语言异常。使用这些函数的 AOT 对象在 Unix 系统上链接时需要系统数学库 `-lm`。

原生后端支持数组、元组和结构体相互嵌套，叶子类型可为数值、布尔值或字符串。这些类型可在函数间传递和返回，也可保存在全局变量。通过同一数组引用访问的值保持一致。JIT 在原生调用成功后写回数组修改，解释器回退时由解释执行完成写入。

元组和结构体支持构造、逐字段比较、读写结构体字段、多返回值和元组解构。结构体赋值和传参保持按值语义。比较嵌套字段时，元组和结构体按值比较，数组按引用比较。新建数组的聚合元素需要赋值后才能读取。

AOT 和 JIT 支持函数值、闭包与间接调用。闭包捕获受原生后端支持的值，数组和闭包形成的引用图可在 JIT 与解释器之间传递。间接调用的目标需要包含在已编译的调用图中。普通 JIT 模式遇到调用图外的目标时会回退到解释器。

AOT 和 JIT 支持类实例、字段访问、类与接口类型检查和转换，以及虚方法和接口方法分派。原生调用保留对象的引用身份，成功后会写回对已有对象字段的修改。普通 JIT 模式遇到调用图外的方法实现时会回退到解释器。

原生函数支持 `throw`、类型化 `catch`、`finally` 和 `defer`。异常可以经过直接调用、间接调用和方法分派传播。JIT 把异常交给解释器中的调用方时，会保留异常发生前的写入和输出。

原生入口支持 `async`、`await`、`yield`、异步虚方法与接口方法，以及 `std.async.sleep`。调度器按队列恢复协程，保留挂起的调用栈，并在入口返回后继续运行待处理任务。使用这些指令的 AOT 对象需要链接安装目录中的 `xlang_native_tasks` 静态库。Windows 可用 `cl source.obj xlang_native_tasks.lib`，其他平台可用 `c++ source.o -lxlang_native_tasks -pthread -o app`，并将库目录加入链接搜索路径。

原生调度器也支持同步和异步生成器。`foreach` 可迭代、嵌套或中途退出，显式退出会关闭生成器并执行其清理代码。生成器内的异常传回消费方，异步生成器可等待调度器中的任务。

`xf source.x` 将格式化结果输出到标准输出，`xf --write source.x` 写回文件。`xf --check source.x` 在需要格式化时返回 1，读取或词法错误返回 2。格式化使用制表符缩进，调整常见的行内空格，并保留字符串、注释、UTF-8 BOM 和已有的 LF/CRLF 换行风格。

`xd disasm app.xmod` 离线查看模块的函数、入口、局部变量槽和字节码。`--function N` 按函数索引筛选。指令位置和跳转目标都是从函数字节码开头计算的十进制偏移，包含开头的 4 字节局部变量槽计数。旧模块也可以反汇编，缺少名称的函数用索引标识。

`xd trace app.xmod` 解析依赖并用解释器运行模块，将实际执行的指令、任务编号、调用深度和函数位置输出到标准错误。程序继续使用标准输出，并保留原退出码。追踪中的函数索引按运行时链接后的模块计算。

以 `xl --stdio` 启动语言服务器。服务器通过 UTF-16 位置同步增量编辑，支持词法、语法和编译器语义诊断。支持拉取诊断及刷新请求的客户端使用拉取诊断，其他客户端接收推送诊断。分析本地导入时优先使用编辑器中未保存的内容。

- 通过 F12 跳转到函数、变量和具名类型声明。函数跳转使用编译器的重载解析。也可查看变量的类型定义、查找引用与高亮当前文档中的引用。
- 查看悬停签名、参数提示和推断类型提示。补全提供关键字、当前文档声明、局部名称，以及命名空间和导入别名下的成员。
- 使用文档大纲、工作区符号、折叠、扩展选区和导入链接。服务器还提供语义高亮，以及使用 `xf` 规则的文档和选区格式化。
- 引用搜索索引工作区内的 `.x` 文件，包括未打开的文件。可以重命名普通局部变量和参数，也可以跨文件重命名具有唯一声明的模块或命名空间函数、全局变量和具名类型。遇到有歧义的引用、冲突的名称或无法完整分析的相关文件，服务器会拒绝重命名。编辑器分析使用本地源码，远程和包导入由项目构建处理。

VS Code 可通过仓库中的扩展接入 `xl` 和 `xd`。[xlang 扩展](plugins/vscode/README.md)

用 `xc --debug source.x -o app.xmod` 生成带源码位置的模块，再运行 `xd debug app.xmod`。调试器在执行第一条指令前暂停，可输入 `break source.x:12` 在可执行的源码行上设置断点，或用 `break main` 设置函数入口断点。`continue` 继续执行，`step` 执行到下一处源码行位置，`stepi` 执行一条字节码。`backtrace` 显示当前任务的调用栈和限定函数名，`locals` 显示参数和已初始化局部变量的源码名与值，`clear` 清除断点，`quit` 结束调试。应用的标准输出与调试提示分别写入 stdout 和 stderr。

预编译库可用 `xc --library --debug lib.x` 生成源码位置，以便在库内设置行断点。调试信息包含源码路径和变量名，调试构建保留局部复合值。VS Code 的变量面板可以展开数组、元组、结构体、对象字段和闭包捕获值。较早的模块可继续使用函数断点、指令单步和槽位查看。独立 VM 工作线程和同步 C 回调支持断点、单步以及栈帧和变量查看。有活动 xlang 调用者时，回调的调用栈也显示这些调用帧。

当前语法使用 `func` 和半角标点。已支持 `int32`（也可写为 `int`）、`bool`、字符串、局部变量及类型推断、函数调用、`if`、`while`、`break` 和 `continue`。局部变量需初始化，条件需为布尔值。整数溢出和除零会报运行时错误，`&&` 和 `||` 采用短路求值。

标准库源码位于 `lib`。用 `import "std.encoding" as encoding;` 等语句导入，编译器会将用到的模块编入产物。在已安装的环境中，源码位于 `lib/xlang`，可用 `XLANG_STDLIB_DIR` 指定其他目录。各模块的标准库操作可在启用或关闭 FFI 的构建中使用。见[标准库 API](lib/README.md)。

编译器在 `_WIN32` 分支中使用宽字符 API 读取 `XLANG_STDLIB_DIR` 和可执行文件路径。其他系统使用 `getenv` 读取环境变量，Linux 通过 `/proc/self/exe` 定位可执行文件，macOS 使用 `_NSGetExecutablePath`。如果无法从可执行文件位置找到标准库，编译器会检查构建时配置的源码目录和安装目录。

`$"Hello, {name}. Total: {count + 1}"` 在字符串中插入表达式。表达式从左到右各求值一次，支持字符串、布尔值、整数、浮点数和枚举。枚举输出其整数值。用 `{{` 和 `}}` 写出字面花括号，普通字符串的转义也可在插值字符串中使用。

整数类型包括 `int8`、`int16`、`int32`、`int64`、`uint8`、`uint16`、`uint32`、`uint64` 和独立的无符号 8 位类型 `byte`。整数字面量默认是 `int32`，可根据变量声明、参数类型或运算上下文使用其他宽度。不同整数类型之间使用 `cast<T>(value)`，转换和算术都会检查目标范围。

整数支持 `&`、`|`、`^`、`~`、`<<`、`>>` 及对应的复合赋值。移位数必须小于类型位宽且不为负，左移溢出会报错，有符号整数右移保留符号。

浮点类型包括 `float16`、`float32` 和 `float64`，支持四则运算及比较。`0.5`、`1e-3` 等字面量默认是 `float64`，也可由上下文指定宽度。结果舍入到目标精度，溢出和除零会报错。整数与浮点数之间用 `cast<T>(value)` 转换，浮点转整数向零截断并检查范围。

类可声明 `public operator +(other: T) -> T { ... }`，用 `this` 访问左操作数。一元成员运算符无显式参数。模块也可声明运算符，至少一个参数须为类、接口或枚举。直接导入的模块可以通过 `public` 导出顶层运算符。编译器按静态类型分派，优先匹配左侧成员，再查找模块声明。可重载算术、位运算、比较和一元 `!`，比较和 `!` 必须返回 `bool`。

字符串支持用 `+` 拼接、用 `+=` 更新可变变量或成员。两个操作数都必须是字符串，`==` 比较其内容。

`(42, true)` 创建一个元组，类型为 `(int32, bool)`。函数可以声明 `-> int32, bool` 并用 `return 42, true;` 返回多个值，或直接返回同类型元组。`tuple(number, flag) = pair;` 将元组按顺序赋给已有的可变目标，右侧只求值一次。相同类型的元组可逐元素比较。

使用 `import "./helper.x" as helper;` 导入相对路径下的源码，然后用 `helper.funcName()` 调用其中声明为 `public` 的函数。依赖随入口文件一起编译，运行时只需要生成的模块。

启用 `XLANG_ENABLE_HTTP` 的构建可以直接导入 HTTP 或 HTTPS 上的 `.x` 源文件。远程源码中的相对导入以下载后的 URL 为基准。编译器将远程源码与应用一起编译，运行时无需重新下载。

远程库可用 `import "https://example.com/math.xmod", type=module, version=">=1.2.0,<2.0.0" as math;` 导入。也可在项目依赖中声明 `math = { url = "https://example.com/math.xmod", version = "1.2.3" }`，再用 `type=package` 导入。两种写法都接受可选的 `hash="sha256:<64 位十六进制摘要>"`，校验指定库文件。编译器读取远程库自带的依赖，从重定向后的 URL 下载其余相对路径依赖，并把整条依赖链嵌入输出。远程二进制库使用 xlang 模块依赖，原生库经本地导入。

导入本地的已打包库时，编译器也可读取库内依赖，实例化引用这些依赖的公开泛型。

`xc --library helper.x -o helper.xmod` 可单独编译库模块。库模块包含全局初始化代码，并且无需声明 `main`。

`import "./helper.xmod", type=module as helper;` 导入已编译的库。编译器从源码位置读取库的签名，运行时从导入方 `.xmod` 所在目录查找依赖。发布时保留相对路径布局，并一起提供可执行模块与所有库模块。库可导入其他库，共用的库只初始化一次。运行时在执行入口前检查缺失的依赖、循环和签名不匹配。

可以用 `xc --library --library-version 1.2.3 helper.x` 标记库版本，库项目会自动使用清单中的 `project.version`。二进制库和包导入可写 `version=">=1.2.0,<2.0.0"`，项目依赖也支持相同约束。普通版本字符串按字面匹配，带比较符的范围按语义版本比较。编译和加载模块时都会检查记录在导入中的版本约束。

导入可用 `platform=windows|linux` 和 `arch=x64|arm64` 筛选编译器所在平台与架构。两项同时指定时须都匹配。同一别名可用于互斥的平台导入，编译器只读取匹配的文件。

库导出根源文件中的公开函数和全局变量。模块接口支持基本类型，以及由这些类型组成的数组、元组、函数类型和 `task<T>`。公开函数支持重载、命名空间和 `async`。跨模块传递数组会共享引用，闭包保留捕获值，任务可在导入方 `await`。`helper.counter += 1` 会更新库中的同一个全局变量。导入的 `const` 变量可读取，赋值会报编译错误。

库可用 `public using Pair = (int32[], bool);` 导出模块接口支持的类型别名。导入方可以写 `helper.Pair`，也可以用 `public using` 为它声明自己的别名。别名在编译时展开，修改库中的别名后需重新编译使用方才能应用新定义。

`public enum` 也可通过 `.xmod` 导出。导入方可访问成员、转换为 `int32`，或在函数签名和全局变量中使用该枚举。不同库定义的同名枚举拥有各自的类型身份。运行时校验导入枚举的成员名称与值。

`public interface` 可跨 `.xmod` 导出。导入方可以继承或实现该接口，也可以调用由库对象实现的方法。接口继承、方法重载和动态分派在跨模块调用时仍然有效。链接器在运行入口前校验库的接口签名。

接口方法、虚方法和抽象方法也可声明为 `func async`。实现和重写保持相同的异步签名。通过接口或基类调用时，VM 先选择实际方法，再返回可等待的 `task<T>`。

`public class` 可跨 `.xmod` 导出。导入方可调用可访问的构造器和成员，继承非 `final` 类并重写虚方法。字段访问权限、`const` 和抽象方法规则与同文件声明一致。链接器会校验类的基类、接口、字段布局和方法签名。

库入口源码中的 `public template` 函数、类和接口可从 `.xmod` 实例化。库文件保存模板声明，实例化时可引用同一库的公开符号、模板和所声明的二进制依赖。模板调用的库函数和访问的库全局变量与普通二进制导入共享同一个库实例。

在模块或命名空间中可用 `using Count = int32;` 为已有类型声明别名。别名与原类型可互换，`public using` 可通过导入访问，循环别名会报编译错误。

模块和命名空间可以声明全局 `var` 和 `var const`。全局变量需要初始化表达式，可省略类型。依赖中的全局变量先初始化，各模块内按声明顺序初始化，完成后再进入 `main`。导入方可通过别名访问 `public` 全局变量。

模块变量可写成 `var thread_local counter = 0;`。同一个 VM 线程上的任务共享该变量，每个并行 worker 的 VM 执行自己的初始化并持有独立的实例。公开变量的线程局部属性属于二进制模块契约。AOT 与 JIT 的协程也共享其调度器对应的变量实例。

数组使用 `T[]`，元素可以是标量、类、接口、枚举、元组、函数值或另一个数组。用 `[1, 2, 3]` 创建数组，或用 `new T[](n)` 分配固定长度。数值、布尔、字符串和类或接口引用分别初始化为 `0`、`false`、空字符串和 `null`。枚举、元组、函数值和内层数组元素须先赋值再读取。空字面量 `[]` 需要明确的数组类型，例如 `var items: int32[] = [];`。

数组支持 `len(items)`、从零开始的索引和元素赋值。赋值和传参共享同一个数组，`==` 比较是否为同一个数组。数组变量之间要求元素类型完全一致，向类或接口数组写入单个元素时支持正常的引用转换。`T[][]` 是内层长度可不同的嵌套数组，用 `items[i][j]` 访问。越界和负长度会报运行时错误。

`for (var i = 0; i < len(items); i++) { ... }` 支持可选的初始化、条件和步进。初始化声明的变量只在循环内可见。`continue` 执行步进后再检查条件，省略条件表示一直循环，直到 `break` 或 `return`。

`foreach (item : items) { ... }` 按索引顺序遍历数组，`foreach (item, index : items) { ... }` 同时提供从零开始的索引。数组表达式在进入循环时求值一次。元素和索引变量是当前迭代的局部副本。

`outer: for (...) { ... }` 为循环命名，`break outer;` 退出该循环，`continue outer;` 进入该循环的下一次迭代。`while`、`do ... while` 和 `foreach` 也支持标签。标签在循环体内有效，跳转会执行所离开作用域的 `defer` 和 `finally`。

`foreach (n : start..end)` 递增遍历整数半开区间，`start..=end` 包含结束值。端点在进入循环时从左到右各求值一次，起点大于终点时循环为空。端点使用相同的整数类型，迭代变量继承该类型。可用 `foreach (n, index : start..end)` 获取从零开始的索引。

`func generator numbers(n: int32) -> int32 { yield n; yield n + 1; }` 声明同步生成器。调用返回 `generator<int32>`，函数体在 `foreach` 请求下一个值时运行，每次 `yield value;` 后暂停。循环提前退出会关闭生成器并执行已注册的 `defer` 和 `finally`。生成器抛出的异常传给迭代者，结束后的生成器再次遍历为空。用 `public func generator` 可从编译后的库导出。

`func async generator` 同样返回 `generator<T>`，生成器可在两次产出之间 `await` 任务，或用 `yield;` 让出执行权。等待期间其他任务可以继续运行。提前退出时，异步生成器中的清理代码也可以等待任务。取消迭代任务会中断其正在等待的生成过程。

`do { ... } while (condition);` 在第一次检查条件之前执行循环体。`continue` 跳到条件检查，`break` 直接退出循环。

`defer { ... }` 在当前作用域退出时执行。作用域内已到达的多个 `defer` 按逆序执行，包括通过 `return`、`break` 或 `continue` 退出的情况。返回值在执行清理前求值，清理代码读取局部变量当时的值。

`throw value;` 可抛出有类型的值。异常跨作用域和函数传播时会执行已注册的 `defer`。用 `try { ... } catch (error: Error) { ... } finally { ... }` 处理异常，`catch` 按声明顺序匹配，类和接口按实际对象类型匹配。`catch { ... }` 捕获任意抛出的值，必须放在最后。`throw;` 在 `catch` 内重新抛出原来的值。`finally` 在正常离开和异常传播时都执行。

`enum Mode { Idle, Run = 1 << 3, Stop }` 声明独立的枚举类型，使用 `Mode.Run` 访问成员。成员值为 `int32`，从零开始递增，也可用整数常量表达式和先前的成员显式指定。值相同的成员可作别名。枚举可以作参数和返回值，跨文件使用时需要 `public enum`。

枚举与 `int32` 之间使用 `cast<int32>(Mode.Run)` 或 `cast<Mode>(n)` 显式转换。转入枚举时，整数必须对应声明中的一个成员值。

`switch (value)` 支持整数、`bool`、字符串和枚举。选择表达式只求值一次。`case A, B:` 可将多个同类型字面量或枚举成员分到同一分支，`default:` 处理其余值。每个分支结束后退出 `switch`，也可用 `break` 提前退出。`continue` 跳转到外层循环的下一次迭代。

`match (value) { pattern => result, _ => fallback }` 按顺序匹配并返回第一个命中分支的结果，选择表达式只求值一次。模式支持字面量、枚举成员、整数区间、嵌套元组、`_` 通配符和 `var name` 绑定。`pattern if condition => result` 可加布尔条件，条件和结果都可使用本分支绑定的变量。最后一条分支必须使用覆盖剩余输入的无条件模式。

`class` 支持带类型的字段、实例方法和 `construct` 构造器。用 `new Counter(0)` 或 `Counter(0)` 创建对象，在方法和构造器里用 `this` 访问当前实例。字段和方法默认仅在类内可见，`public` 对外开放访问，构造器默认公开。未声明构造器时提供无参构造器。

`struct Point { x: int32; y: int32; }` 声明具名值类型。`Point(3, 4)` 按字段声明顺序构造，`p.x` 读取字段，`p.x = 5` 更新可变变量中的字段。赋值和传参采用按值语义，数组和类实例等引用字段仍共享其引用目标。用 `const` 声明只读字段，`public struct` 可由编译后的库导出。

编译器在 MIR 上分析结构体和元组的使用。当一个值只在同一基本块中用于读取字段，或只存入一个未重新赋值的局部变量后进行这样的读取时，编译器直接使用字段值，可省去聚合分配。构造参数仍按原顺序求值。

字段初始化表达式在构造器主体之前按声明顺序执行。`var const` 字段必须有初始化表达式。未显式初始化的整数、布尔、字符串和类引用分别从 `0`、`false`、空字符串和 `null` 开始，数组和枚举字段必须先赋值才能读取。对象通过引用传递，用 `==` 比较身份。

VM 在分配时触发两代 GC。年轻代收集复制存活对象，全堆收集也压缩老年代。对象字段、数组和元组元素、闭包捕获值以及运行时字符串字节与各自的记录一起搬迁，稳定句柄保留引用身份。任务上下文固定地址。收集器从全局变量、调用栈和待传播的异常等根追踪，回收失去可达性的引用环。

模块级函数可用 `func async work() -> int32 { ... }` 声明。调用会将任务排入队列并返回 `task<int32>`，`await work()` 等待结果并重新抛出任务中的异常。同步函数也可以等待任务，`main` 可声明为异步函数。VM 按队列顺序协作调度，`yield;` 主动让出执行权。主函数返回后会继续执行已排入队列的任务，等待环和无人处理的任务异常会报运行时错误。

`import "std.async" as tasks;` 提供 `tasks.sleep(milliseconds)`。它返回 `task<void>`，可同时启动多个计时器。任务等待计时器时，调度器继续运行其他就绪任务。

`tasks.readText(path)` 返回 `task<string>`。后台线程读取普通文件，VM 继续调度就绪任务。路径相对于进程的当前目录，单个文件最多 16 MiB。`await` 返回文件内容，读取失败时抛出字符串异常，可用 `catch (error: string)` 处理。

`tasks.writeText(path, text)` 返回 `task<void>`，在同一后台队列中按提交顺序写入文件。它可创建文件或原子替换已有普通文件，目标父目录需已存在。相对路径也以进程当前目录为基准，单次最多写入 16 MiB。写入失败通过 `await` 抛出字符串异常。

启用 `-DXLANG_ENABLE_FFI=ON` 并让 CMake 找到 libffi 后，`x` 可调用 C 动态库。动态库路径相对于编译后的 `.xmod` 文件。以下示例使用 C 默认调用约定。

```x
import "./math.dll", type=dynamic as native;
[extern = "native.add"]
func add(a: int32, b: int32) -> int32;
```

C 调用支持整数、`bool`、`float32`、`float64` 和以 NUL 结尾的 C 字符串，也可返回 `void`。字符串在调用边界复制。调用在当前任务同步执行。

`cptr` 表示 C 的不透明指针，可用于参数、返回值和结构体字段。可比较两个指针或与 `null` 比较。指针指向的资源由 C API 管理，需按该 API 的所有权约定调用释放函数。

C 可变参数函数用 `[variadic = N]` 声明前 `N` 个固定参数。每种参数组合用一个带类型的签名声明，同一 C 符号可以有多个 xlang 重载。运行时按照 C 规则提升尾部参数，例如将 `float32` 提升为 `float64`，将窄整数和 `bool` 提升为 C 的 `int`。

用 `func(T) -> R` 形参向 C 传递函数或闭包。C 可在当前调用期间从同一线程同步调用它。回调支持 C 兼容标量、嵌套结构体和 `cptr`，C 字符串可作为回调输入。回调中的 xlang 异常会在 C 函数返回后传播。

用 `std.ffi.retain(callback)` 得到稳定的 `cptr`，在 C 保存回调地址后，可以通过后续同线程的原生调用触发回调并获得返回值。其他线程的通知使用 `std.ffi.retainDeferred(callback)`。这类回调返回 `void`，参数会复制后交给原 VM 的调度器，支持标量、字符串和不含指针的值结构体。C 端解除注册、完成正在进行的调用后，用 `std.ffi.release(pointer)` 释放绑定。`std.ffi.callbacksAvailable()` 查询当前运行时的回调支持。

`std.ffi.retainSynchronous(callback, timeoutMilliseconds)` 允许 C 线程等待原 VM 执行回调并取得返回值。原 VM 需要有机会调度回调，例如在启动原生线程后挂起当前任务。若超时前回调尚未开始，C 端收到零值，该次回调会被跳过。回调开始后，C 调用会等待其执行完毕，传入的借用指针在回调期间有效。释放前先在 C 端解除注册并等待调用结束。

对于会在内部等待原生回调线程的 C 函数，可在 `[extern="library.symbol"]` 旁声明 `[threaded]`。C 函数在辅助线程执行，原 VM 同步等待并处理已注册的回调。通过 `retainSynchronous` 创建回调，并以 `cptr` 参数传入此类函数。

`byte[]` 参数映射为 `uint8_t *`，长度由签名单独声明和传入。运行时在调用前复制缓冲，返回时将修改写回原数组。同一次调用传入同一个数组时共享缓冲，空数组传递空指针。C 函数只可在调用期间访问对应范围。

字段包含 C 兼容整数、`bool`、`float32`、`float64`、`cptr` 或其他 C 兼容结构体的非空 `struct` 可按值传入 C，也可作为返回值。xlang 字段的顺序和类型须与 C 声明一致，布局和填充由 libffi 按主机 C ABI 计算。

使用 `-DXLANG_ENABLE_C_HEADERS=ON` 构建编译器后，可以写 `import "./sample.dll", type=dynamic, header="./sample.h" as sample;`，通过 `sample.some_function(...)` 调用头文件声明的原生函数。静态库使用 `type=static` 和已注册的库名。编译器通过 libclang 读取当前主机 ABI 下的声明，支持标量、指针、常规布局结构体和同步回调。对于 C 可变参数函数，固定参数使用头文件中的类型，额外参数按调用处的 C 兼容标量类型推导并执行 C 的默认参数提升。位字段、联合体和显式打包结构需要单独的绑定。运行 `.xmod` 时仍使用启用 FFI 的运行时。

对于链接进 `x` 的 C 静态库，使用 `import "math", type=static as native;`，并复用 `[extern = "native.add"]` 声明。库名 `math` 对应注册表中的逻辑名称。构建时启用 `XLANG_ENABLE_FFI`，用 `XLANG_STATIC_FFI_LIBRARIES` 指定静态库目标或文件路径，用 `XLANG_STATIC_FFI_REGISTRY_SOURCE` 指定注册表源码的绝对路径。注册表应引用静态库的真实 C 声明，并保证 xlang 声明与 C 签名一致。

```cpp
#include "runtime/static_foreign.h"
#include "math_api.h" // Declares the C function add.

std::span<const x::static_foreign_symbol> x::static_foreign_symbols()
{
	static const static_foreign_symbol symbols[] = {
		{"math", "add", reinterpret_cast<native_function>(&add)},
	};
	return symbols;
}
```

使用 LLVM 21 和 `-DXLANG_ENABLE_JIT=ON` 构建后，可通过 `x run --jit program.xmod` 在函数首次调用时编译并缓存机器码。当前支持 `bool`、所有整数和浮点类型的算术与比较、字符串的拼接与比较，以及这些类型的全局变量读写、分支、循环和直接调用。遇到解释器专用指令或超过原生调用栈上限时，会回到解释器执行。`x run --jit-only program.xmod` 要求入口函数及其直接调用链生成机器码。默认运行方式为解释执行。

可通过 CMake 的 `CMAKE_PREFIX_PATH` 指定第三方库安装目录。使用动态构建的 LLVM 或 libffi 时，Windows 上还需将相应 DLL 的目录加入 `PATH`。

程序可用 `std.runtime.reload(path)` 在安全点加载兼容的 `.xmod`。相对路径以当前应用模块的目录为基准。成功替换返回 `true`，字节码和字符串表无变化时返回 `false`。已有全局变量、堆对象和暂停任务继续有效。正在运行或暂停的栈帧保留原函数体，后续调用使用更新后的函数体。全局布局、类型索引、函数签名、符号及依赖契约须保持兼容。读取、校验或兼容性检查失败时抛出字符串异常。

类字段可重新排序、添加、移除或更改类型。现有对象保留身份和引用关系，名称和类型一致的字段保留原值，新加或改型的可变字段取类型默认值，构造后的新对象使用新版初始化逻辑。旧栈帧仍可访问它原来使用的字段，包括已移除或改型的字段。保留同名字段时，访问权限和可变性须一致。跨重载传入的 worker 对象保留名称和类型兼容的字段。

`std.runtime.watchReload(path, intervalMilliseconds, onEvent)` 启动可取消的后台任务。它从进程当前目录解析相对路径，在替换文件创建或修改后尝试重载。Windows、Linux 和 macOS 上会优先读取原生目录事件，其余环境通过文件元数据检查变更。每次尝试向回调传递 `ReloadEvent`，其中包含是否应用了新版本和错误消息。

`std.runtime.collectionStats()` 返回当前 VM 的 GC 指标，包括新生代和老年代节点数、各类收集次数、回收和移动的节点数、移动字节数，以及最近和最长的停顿时长。停顿时长以纳秒计。

GC 把标记、回收和移动工作分批安排在分配点和解释器安全点。标记批次重新扫描根，写屏障记录执行期间新增的引用。搬移批次限制处理的节点数和字节数，单个对象的搬移在同一批完成。达到分配上限时会立即尝试完整收集。`markSlices` 记录标记批次数，`std.runtime.compactionSlices()` 返回回收和搬移的批次数。

`class Derived : Base` 使用单继承并可赋给基类变量。`protected` 成员可在本类和派生类内访问。`func virtual` 声明虚方法，`func override` 必须匹配基类签名。执行时按对象的实际类型选择实现，`base.method()` 显式调用基类实现。`final class` 禁止继承，`func final override` 禁止再次重写。

构造器先执行基类构造器，再初始化本类字段并执行构造器主体。基类需要参数时，将 `super(...)` 或 `base(...)` 写为第一条语句。可访问的无参基类构造器可省略调用。

`interface Measurable { func measure() -> int32; }` 声明公开的方法签名。`class Item : Base, Measurable, Printable` 可以同时继承一个基类并实现多个接口，也可以从接口直接开始。每个接口方法都需要签名匹配的 `public func`，可以由基类提供。接口可用作参数、返回值和字段，通过接口调用时会选择实际对象的实现。

`interface Combined : Measurable, Printable` 可继承多个接口。子接口可隐式转换为任意祖先接口，实现子接口的类也必须实现所有继承的方法。菱形继承中相同的签名会合并，子接口可以原样重声明继承的签名。名称和参数相同但返回类型不同的继承签名会报错。

`func static` 声明类方法，使用 `Factory.make(...)` 调用。静态方法遵守成员访问权限，可由派生类继承。`this` 和 `base` 需要实例接收者。

`var const name = value;` 声明初始化后不能重新赋值的局部变量，仍可推断类型。若值是数组或对象，`const` 限定该变量本身，针对可变元素或成员的写入仍然有效。

对类和接口引用，`value is T` 检查实际对象是否属于目标类或实现目标接口，`null` 得到 `false`。`value as T` 返回匹配的引用，转换失败得到 `null`。`cast<T>(value)` 在非空对象类型不匹配时报运行时错误，空引用转换后仍为空。

`object` 可以保存任何非 `void` 的值，包括数值、枚举、数组、元组、函数值和类实例。保存到 `object` 时保留值的实际类型，用 `is T` 检查，用 `cast<T>(value)` 取出匹配的值。类和接口也可用 `as T`。不同实际类型的值进行动态相等比较时结果为假。`typeof(value)` 返回实际类型名称，空引用返回 `"null"`。动态对象变量、字段及数组元素可以初始化为 `null`。

当 `object` 保存类实例时，可用 `value.field` 读取公开实例字段。字段读出后类型为 `object`，写入时按字段声明检查值的类型和可变性。使用 `as T` 或 `cast<T>` 取得具体类或接口引用后可调用其方法。

`abstract class Shape` 可声明 `public func abstract area() -> int32;`，也可包含字段、构造器和普通方法。抽象类可作为引用类型，可将尚未实现的方法和接口交给派生类。具体派生类必须实现所有抽象方法和接口方法，且实例必须由具体类创建。

函数、方法、构造器和接口签名都支持按参数列表重载。编译器按参数个数和实参的静态类型选择匹配项，优先选择类型更具体的签名。参数列表相同的声明会报重复错误，存在多个无法区分的匹配项时会报歧义。重写和接口实现会匹配完整签名。

`func(int32) -> int32` 是函数值的类型。可将模块函数赋给变量、作为参数传递或返回，重载函数需要明确签名。`func([offset], n: int32) -> int32 { return offset + n; }` 创建闭包。捕获列表中的局部变量和参数在创建时按值捕获，闭包内的捕获绑定只读。捕获的数组和对象仍共享原引用。

`template<T> func identity(value: T) -> T { return value; }` 声明泛型函数。可用 `identity(42)` 推断类型，也可用 `identity<int32>(42)` 显式指定，其中 `<` 紧跟函数名。可从实参的数组、元组、函数签名及泛型类型中推断，仍缺少的类型可由调用结果的上下文补齐。同名普通函数有匹配项时优先使用普通函数。编译器为每组使用到的具体类型生成并复用一份实现。`public template<T> func` 可通过导入调用。

`template<T> class Box { public var value: T; }` 和 `template<T> interface Reader { func read() -> T; }` 声明泛型类和接口。类也可用 `template Box<T> { ... }` 写法。使用 `Box<int32>` 指定类型，构造可写成 `new Box<int32>()` 或 `Box<int32>()`。不同类型实参生成不同的类型，泛型类可继承或实现带具体类型实参的基类和接口。

可用 `template<T: Base & Reader<V>, V>` 约束泛型参数。每个约束必须是类或接口，可以引用同一模板的其他类型参数。编译器在实例化时校验继承或实现关系，显式和推断的实参遵循相同规则。

下文保留语言设计说明。构建和运行方式以本节记录的当前实现为准。

1. 概述
xlang 是一门面向系统与应用的通用编程语言，结合了静态类型的严谨性与动态类型的灵活性。它设计为堆栈式虚拟机，支持垃圾回收（GC），既可解释执行，也可通过 LLVM 进行 JIT 编译优化，并最终可编译为自定义字节码模块。xlang 强调模块化与可扩展性，支持本地与远程导入，并能够与 C 语言库无缝交互。

2. 核心特性
	1. 类型系统
		* 静态类型：所有变量、函数参数和返回值在编译时类型已知
		* 类型推断：不设置类型时可自动推断类型
		* 类与接口：支持单继承、多接口实现
		* 泛型：支持编译时多态，通过模板参数实现泛型编程
		* 动态类型（object）：支持 object 动态类型，可存储任意类型值，运行时解析类型信息

	2. 运行时设计
		* 堆栈式虚拟机：基于栈的操作指令集，高效执行自定义字节码
		* 垃圾回收：精确分代式 GC，自动管理堆内存
		* 双模执行：
			* 解释执行：直接运行字节码，适合开发调试
			* JIT 编译：通过 LLVM 将热点代码编译为本地机器码，提升性能
		* 协程支持：内置 async/await 语法，基于用户级协程实现非阻塞异步编程

	3. 编译与链接
		* LLVM 集成：利用 LLVM 进行中间优化和代码生成
		* 字节码格式：自定义可扩展二进制格式，包含元数据与指令流
		* C 互操作：
			* 导入静态库（import lib "static:libname" as alias）
			* 导入动态库（import lib "dynamic:libname" version ">=7.68.0" as alias）

	4. 项目与模块
		* 命名空间：支持嵌套命名空间，避免命名冲突
		* 模块系统：每个文件是一个模块，可独立编译
		* 项目定义：通过 .xproj 文件管理依赖、编译选项和目标
		* 多依赖导入：通过 .xproj 文件中的依赖配置管理

3. 语法示例
	1. Hello World，见 `examples/hello.x`。

	2. 类与接口
	```x
	import "std.numeric" as math;

	namespace shapes {
		interface Drawable {
			function draw（）;
		}

		class Shape {
			var x: int;
			var y: int;
			
			construct（x: int, y: int） {
				this.x = x;
				this.y = y;
			}
			
			function area（） -> float;
		}

		class Circle : Shape, Drawable {
			var radius: float;
			
			construct（x: int, y: int, radius: float） {
				super（x, y）;
				this.radius = radius;
			}
			
			function override area（） -> float {
				return math.pi * radius * radius;
			}
			
			function override draw（） {
				io.println（f"Drawing circle at（{x}, {y}）"）;
			}
		}
	}
	```

	3. 枚举
	```x
	namespace result {
		enum T {
			None,
			One,
			Two,
		}
	}
	```

	4. 模板函数
	```x
	namespace collections {
		template list<T> {
			function push（item: T） {
				items = append（items, item）
			}

			function pop（） -> T {
				return items[len（items） - 1]
			}

			var items: T[]
		}
	}
	```

	5. 导入
	```x
	import "std"
	import "std.io" as io
	import lib "static:libname" as cslib
	import lib "dynamic:libname" version ">=7.68.0" as cdlib
	```

	6. object 动态类型
	```x
	namespace dynamic {
		function test_object（） -> void {
			// 声明动态类型变量，可赋值任意类型
			var obj: object;
			obj = 42;
			io.println（f"obj（int）: {obj}, type: {typeof（obj）}"）; // 输出: obj（int）: 42, type: int
			
			obj = "hello dynamic";
			io.println（f"obj（string）: {obj}, type: {typeof（obj）}"）; // 输出: obj（string）: hello dynamic, type: string
			
			obj = shapes.Circle（10, 20, 15.5）;
			io.println（f"obj（Circle）: {obj.x}, {obj.y}, type: {typeof（obj）}"）; // 输出: obj（Circle）: 10, 20, type: shapes.Circle
			
			// 类型断言：安全转换为指定类型
			if（obj is shapes.Circle） {
				var circle = cast<shapes.Circle>（obj）;
				circle.draw（）; // 调用 Circle 的 draw 方法
			}
			
			// 类型检查与强制转换
			try {
				var num = cast<int>（obj）; // 类型不匹配，抛出类型转换异常
			} catch（TypeError e） {
				io.println（f"Type error: {e.message}"）;
			}
		}
	}
	```

	7. async/await 协程
	```x
	import "std.io" as io;
	import "std.time" as time;
	import "std.async" as async;

	namespace coroutine {
		// 定义异步函数
		function async fetch_data（url: string） -> string {
			// 模拟异步IO操作（如网络请求）
			await coroutines.sleep（1000）; // 非阻塞休眠1秒
			return f"Data from {url}";
		}

		function async process_data（） -> void {
			io.println（"Start processing..."）;
			
			// 并发执行多个异步任务
			var task1 = fetch_data（"https://example.com/1"）;
			var task2 = fetch_data（"https://example.com/2"）;
			
			// 等待所有任务完成
			var [res1, res2] = await coroutines.all（[task1, task2]）;
			io.println（f"Task1 result: {res1}"）;
			io.println（f"Task2 result: {res2}"）;
			
			// 按顺序执行异步任务
			var res3 = await fetch_data（"https://example.com/3"）;
			io.println（f"Task3 result: {res3}"）;
		}

		function main（） -> int {
			// 启动协程调度器并运行异步函数
			coroutines.run（process_data（））;
			io.println（"Main thread continues..."）;
			return 0;
		}
	}
	```



4. 编译与执行模型
	1. 编译流程
	```text
	前端（Frontend）
	-> 词法分析 -> Token流（含错误恢复）
	-> 语法分析 -> AST（抽象语法树）（含源码位置映射+错误恢复）
	-> 符号解析（作用域构建、标识符绑定）
	-> HIR 构建（高层中间表示）（语法糖标准化：复合赋值运算符、自增/自减运算符、布尔运算符、问号操作符、object 构造赋值、字符串插值格式化、循环标签）
	-> 语义分析（类型推导、语义校验）
	-> MIR 构建（中间表示）（语法糖标准化：模式匹配、range 语法、closure、async/await、coroutine/generator 转换）
	-> 类型检查（MIR层面校验）
	-> 泛型/多态展开（monomorphization + 泛型共享 + trait 求解）

	后端（Backend）
	-> 安全点插入（供GC线程暂停程序）
	-> 逃逸分析（细化栈/堆分配策略）
	-> ABI 降级（参数传递方式确定）
	-> LLVM IR 生成（标记 GC Root、插入写屏障）
	-> LLVM IR 优化（内联、常量传播、死代码消除、循环展开、不变量外提）
	-> AOT 编译：
		-> 后端优化（写屏障消除、冗余GC根消除、目标架构特有优化）
		-> 机器码生成（指令选择、调度、SIMD/NEON优化）
		-> 目标文件生成（.o, .obj）
		-> 链接（静态库链接 + LTO + 符号精简）
		-> 可执行文件 / 最终映像
	-> 自定义模块：
		-> 自定义字节码生成
		-> 链接（静态/动态库链接 + 依赖模块）
		-> 自定义模块

	运行时支持（Runtime）
	-> GC 运行时（分代收集 + 增量/并发GC + 内存池）
	-> 线程管理（安全点协作 + 并发控制）
	-> 异常处理（栈展开 + 零成本异常）
	-> 内存管理（内存池 + 越界检测）
	-> 运行时监控/调试（GC指标、调试器接入）
	```

	2. 执行模式
		1. 解释执行
			* 运行时加载模块文件
			* 基于栈的虚拟机逐条解释指令
			* 支持源码断点、指令追踪和热重载
		2. JIT 编译
			* 在函数首次调用时尝试编译
			* 将字节码翻译为 LLVM IR
			* 通过 LLVM 优化并生成机器码
			* 缓存编译后的代码供后续调用
		3. 协程执行
			* 编译期识别 async/await 语法，生成协程状态机
			* 运行时通过协程调度器管理非阻塞任务
			* 协程切换基于栈复用，无内核态切换开销

	3. 链接策略
		```text
		模块 A       ─┐
		模块 B       ─┼-> 运行时加载器 -> 内存中组合 -> 执行
		动态库 C ─────┘
		静态库 C -> 链接到运行时可执行文件 -> 运行初始化时加载到FFI
		```

5. 字节码设计
	1. 指令集架构
	基于栈的虚拟机，不定长指令：
		* 控制流指令

			| 助记符 | 操作数 | 描述 |
			| :--- | :--- | :--- |
			| nop_ | - | 空操作 |
			| halt_ | - | 停机 |
			| ret_ | - | 函数返回 |
			| jmp_ | - | 无条件跳转 |
			| jz_ | - | 为零跳转 |
			| jnz_ | - | 非零跳转 |
			| call_ | - | 函数调用 |
			| callvirt_ | - | 虚函数调用 |
			| callnative_ | - | 原生函数调用 |
			| callinterface_ | - | 接口调用 |

		* 栈操作指令

			| 助记符 | 操作数 | 描述 |
			| :--- | :--- | :--- |
			| pop_ | - | 弹出栈顶 |
			| dup_ | - | 复制栈顶 |
			| dup2_ | - | 复制栈顶两个元素 |
			| swap_ | - | 交换栈顶两个元素 |

		* 常量加载指令

			| 助记符 | 操作数 | 描述 |
			| :--- | :--- | :--- |
			| ldc_null_ | - | 加载 null |
			| ldc_0_ | - | 加载 0 |
			| ldc_1_ | - | 加载 1 |
			| ldc_true_ | - | 加载 true |
			| ldc_false_ | - | 加载 false |
			| ldc_i8_ | - | 加载 int8 常量 |
			| ldc_i16_ | - | 加载 int16 常量 |
			| ldc_i32_ | - | 加载 int32 常量 |
			| ldc_i64_ | - | 加载 int64 常量 |
			| ldc_u8_ | - | 加载 uint8 常量 |
			| ldc_u16_ | - | 加载 uint16 常量 |
			| ldc_u32_ | - | 加载 uint32 常量 |
			| ldc_u64_ | - | 加载 uint64 常量 |
			| ldc_f16_ | - | 加载 float16 常量 |
			| ldc_f32_ | - | 加载 float32 常量 |
			| ldc_f64_ | - | 加载 float64 常量 |
			| ldc_str_ | - | 加载字符串常量 |

		* 局部变量操作

			| 助记符 | 操作数 | 描述 |
			| :--- | :--- | :--- |
			| ldloc_ | - | 加载局部变量 |
			| stloc_ | - | 存储局部变量 |
			| ldarg_ | - | 加载参数 |
			| starg_ | - | 存储参数 |

		* 线程变量操作

			| 助记符 | 操作数 | 描述 |
			| :--- | :--- | :--- |
			| ldthread_ | - | 加载线程变量 |
			| stthread_ | - | 存储线程变量 |

		* 全局变量操作

			| 助记符 | 操作数 | 描述 |
			| :--- | :--- | :--- |
			| ldglobal_ | - | 加载全局变量 |
			| stglobal_ | - | 存储全局变量 |

		* 字段操作

			| 助记符 | 操作数 | 描述 |
			| :--- | :--- | :--- |
			| ldfield_ | - | 加载字段变量 |
			| stfield_ | - | 存储字段变量 |

		* 数组操作

			| 助记符 | 操作数 | 描述 |
			| :--- | :--- | :--- |
			| newarr_ | 类型段索引（u32） | 弹出长度并压入新数组 |
			| arrlen_ | - | 数组长度 |
			| ldelem_ | - | 加载数组元素 |
			| stelem_ | - | 存储数组元素 |

		* 算术运算指令

			| 助记符 | 操作数 | 描述 |
			| :--- | :--- | :--- |
			| add_i8_ | - | int8 加法 |
			| add_i16_ | - | int16 加法 |
			| add_i32_ | - | int32 加法 |
			| add_i64_ | - | int64 加法 |
			| add_u8_ | - | uint8 加法 |
			| add_u16_ | - | uint16 加法 |
			| add_u32_ | - | uint32 加法 |
			| add_u64_ | - | uint64 加法 |
			| add_f16_ | - | float16 加法 |
			| add_f32_ | - | float32 加法 |
			| add_f64_ | - | float64 加法 |
			| sub_i8_ | - | int8 减法 |
			| sub_i16_ | - | int16 减法 |
			| sub_i32_ | - | int32 减法 |
			| sub_i64_ | - | int64 减法 |
			| sub_u8_ | - | uint8 减法 |
			| sub_u16_ | - | uint16 减法 |
			| sub_u32_ | - | uint32 减法 |
			| sub_u64_ | - | uint64 减法 |
			| sub_f16_ | - | float16 减法 |
			| sub_f32_ | - | float32 减法 |
			| sub_f64_ | - | float64 减法 |
			| mul_i8_ | - | int8 乘法 |
			| mul_i16_ | - | int16 乘法 |
			| mul_i32_ | - | int32 乘法 |
			| mul_i64_ | - | int64 乘法 |
			| mul_u8_ | - | uint8 乘法 |
			| mul_u16_ | - | uint16 乘法 |
			| mul_u32_ | - | uint32 乘法 |
			| mul_u64_ | - | uint64 乘法 |
			| mul_f16_ | - | float16 乘法 |
			| mul_f32_ | - | float32 乘法 |
			| mul_f64_ | - | float64 乘法 |
			| div_i8_ | - | int8 除法 |
			| div_i16_ | - | int16 除法 |
			| div_i32_ | - | int32 除法 |
			| div_i64_ | - | int64 除法 |
			| div_u8_ | - | uint8 除法 |
			| div_u16_ | - | uint16 除法 |
			| div_u32_ | - | uint32 除法 |
			| div_u64_ | - | uint64 除法 |
			| div_f16_ | - | float16 除法 |
			| div_f32_ | - | float32 除法 |
			| div_f64_ | - | float64 除法 |
			| mod_i8_ | - | int8 取模 |
			| mod_i16_ | - | int16 取模 |
			| mod_i32_ | - | int32 取模 |
			| mod_i64_ | - | int64 取模 |
			| mod_u8_ | - | uint8 取模 |
			| mod_u16_ | - | uint16 取模 |
			| mod_u32_ | - | uint32 取模 |
			| mod_u64_ | - | uint64 取模 |
			| neg_i8_ | - | int8 取负 |
			| neg_i16_ | - | int16 取负 |
			| neg_i32_ | - | int32 取负 |
			| neg_i64_ | - | int64 取负 |
			| neg_f16_ | - | float16 取负 |
			| neg_f32_ | - | float32 取负 |
			| neg_f64_ | - | float64 取负 |

		* 位运算指令

			| 助记符 | 操作数 | 描述 |
			| :--- | :--- | :--- |
			| and_ | - | 按位与 |
			| or_ | - | 按位或 |
			| xor_ | - | 按位异或 |
			| not_ | - | 按位非 |
			| shl_ | - | 左移 |
			| shr_ | - | 算术右移 |
			| ushr_ | - | 逻辑右移 |

		* 比较指令

			| 助记符 | 操作数 | 描述 |
			| :--- | :--- | :--- |
			| cmp_i8_ | - | int8 比较 |
			| cmp_i16_ | - | int16 比较 |
			| cmp_i32_ | - | int32 比较 |
			| cmp_i64_ | - | int64 比较 |
			| cmp_u8_ | - | uint8 比较 |
			| cmp_u16_ | - | uint16 比较 |
			| cmp_u32_ | - | uint32 比较 |
			| cmp_u64_ | - | uint64 比较 |
			| cmp_f16_ | - | float16 比较 |
			| cmp_f32_ | - | float32 比较 |
			| cmp_f64_ | - | float64 比较 |
			| eq_ | - | 相等 |
			| ne_ | - | 不相等 |
			| lt_ | - | 小于 |
			| le_ | - | 小于等于 |
			| gt_ | - | 大于 |
			| ge_ | - | 大于等于 |

		* 类型转换指令
			| 助记符 | 操作数 | 描述 |
			| :--- | :--- | :--- |
			| conv_i8_ | - | 转换为 int8 |
			| conv_i16_ | - | 转换为 int16 |
			| conv_i32_ | - | 转换为 int32 |
			| conv_i64_ | - | 转换为 int64 |
			| conv_u8_ | - | 转换为 uint8 |
			| conv_u16_ | - | 转换为 uint16 |
			| conv_u32_ | - | 转换为 uint32 |
			| conv_u64_ | - | 转换为 uint64 |
			| conv_f16_ | - | 转换为 float16 |
			| conv_f32_ | - | 转换为 float32 |
			| conv_f64_ | - | 转换为 float64 |
			| cast_ | - | 类型强制转换 |

		* 对象操作指令

			| 助记符 | 操作数 | 描述 |
			| :--- | :--- | :--- |
			| newobj_ | - | 在堆上创建对象 |
			| newstackobj_ | - | 在栈上创建对象 |
			| isnull_ | - | 判断是否为null |
			| typeof_ | - | 获取类型信息 |
			| sizeof_ | - | 获取大小信息 |

		* 异常处理指令

			| 助记符 | 操作数 | 描述 |
			| :--- | :--- | :--- |
			| throw_ | - | 抛出异常 |
			| rethrow_ | - | 重新抛出异常 |

	2. 字节码文件格式
	```text
	header（4 字节小端魔数 0x786C616E）
	版本号（4字节）
	类型段
	导入段
	函数段
	虚表段
	全局段
	成员段
	导出段
	代码段
	数据段
	字符串段
	自定义段（可选）
	```

	版本 1 的模块可以用 zlib 压缩。每个函数的代码以 4 字节小端局部槽数量开头，指令使用单字节操作码，需要操作数时跟随一个小端 32 位值。跳转目标是函数代码内的字节偏移，包含开头的局部槽计数。自定义段 `entry` 存放入口函数索引。

6. 运行时设计
	1. 运行时组件
		* 字节码加载器：验证并加载模块
		* 内存管理器：分代式 GC，包含年轻代和老年代
		* 解释器：执行字节码的主循环
		* JIT 编译器：基于 LLVM 的动态编译模块
		* FFI 桥接层：封装 C 函数调用约定
		* META 反射层：维护动态类型的运行时信息，处理类型检查、转换和断言
		* 协程调度器：
			* 基于 M:N 模型实现用户级协程调度
			* 支持协程挂起 / 恢复、任务队列管理
			* 集成事件循环，处理异步 IO 事件
			* 支持协程间通信（通道、信号量）

	2. 垃圾回收
		采用分代收集算法：
		* 年轻代：复制收集器
		* 老年代：标记压缩收集器
		* 写屏障：记录跨代引用
		* GC 根：栈引用、全局变量、寄存器

	3. C 互操作
		```c
		// C 头文件示例
		typedef struct {
			int x;
			int y;
		} Point;

		void draw_point（Point* p）;
		```

		```x
		// x 绑定
		import lib "static:graphics" as graphics;

		struct Point {
			x: int;
			y: int;
		}

		function draw_point（p: Point） -> void {
			graphics.draw_point（&p）
		}
		```

	4. 动态类型（object）运行时实现
		* object 类型底层存储结构：包含类型标识（TypeID）+ 数据指针
		* 类型信息表：维护 TypeID 到具体类型元信息的映射
		* 类型转换规则：
			* 隐式转换：基础类型间兼容转换（如 int → float）
			* 显式转换：通过 cast 关键字触发，失败抛出 TypeError
			* 类型检查：通过 is 关键字快速判断类型兼容性
			* 性能优化：常用类型的类型检查/转换路径内联优化

	5. 协程运行时实现
		* 状态机生成：async 函数编译为状态机，包含挂起点、恢复点信息
		* 调度策略：
			* 抢占式调度：防止单个协程长时间占用线程
			* 工作窃取：多线程调度器间负载均衡
		* 异步 IO 集成：
			* 封装 epoll/kqueue/iocp 等系统调用
			* 异步任务完成后自动唤醒等待的协程

7. 项目配置
	1. .xproj
		```toml
		[project]
		name = "my-app" # 项目名称
		version = "0.1.0" # 项目版本
		sources = "./src/" # 源代码路径
		entry = "namespace.mainfunc" # 执行入口函数

		[build]
		type = "module" # 也可使用 "executable" 或 "library"
		output = "build/my-app.xmod"

		[dependencies]
		math = { path = "../math/xlang.xproj", version = "1.2.3" }
		```

8. 工具链
	* xc: 编译器, 将.x源文件编译为字节码模块
	* xb: 项目构建，处理依赖和链接
	* xd: 字节码反汇编、指令追踪、源码行与函数入口断点、单步、限定调用栈和源码变量查看
	* xf: 代码格式化工具
	* xl: 通过语言服务器协议提供语义诊断、导航、补全、符号和格式化

9. 设计哲学
	* 可预测性：静态类型确保编译时捕获错误
	* 可扩展性：动态类型提供灵活扩展
	* 灵活性：解释执行便于快速迭代，JIT 编译保证性能
	* 模块化：本地与远程导入支持生态系统发展
	* 互操作性：与 C 生态无缝集成
	* 渐进优化：从解释到 JIT 的平滑过渡
	* 易用性：async/await 语法简化异步编程，降低并发编程门槛
