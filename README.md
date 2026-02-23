# xlang

1. 概述
x 是一门面向系统与应用的通用编程语言，结合了静态类型的严谨性与动态运行的灵活性。它设计为堆栈式运行时，支持垃圾回收（GC），既可解释执行，也可通过 LLVM 进行 JIT 编译优化，并最终可编译为自定义字节码模块。Nexus 强调模块化与可扩展性，支持本地与远程导入，并能够与 C 语言库无缝交互。

2. 核心特性
	1. 类型系统
		* 静态类型：所有变量、函数参数和返回值在编译时类型已知
		* 类型推断：不设置类型时可自动推断类型
		* 类与接口：支持单继承、多接口实现
		* 泛型：通过模板（template）支持编译时多态

	2. 运行时设计
		* 堆栈式虚拟机：基于栈的操作指令集，高效执行自定义字节码
		* 垃圾回收：精确分代式 GC，自动管理堆内存
		* 双模执行：
			* 解释执行：直接运行字节码，适合开发调试
			* JIT 编译：通过 LLVM 将热点代码编译为本地机器码，提升性能

	3. 编译与链接
		* LLVM 集成：利用 LLVM 进行中间优化和代码生成
		* 字节码格式：自定义紧凑二进制格式（.xb），包含元数据与指令流
		* C 互操作：
			* 导入静态库（import lib "static:libname" as alias）
			* 导入动态库（import lib "dynamic:libname" version ">=7.68.0" as alias）

	4. 项目与模块
		* 命名空间：支持嵌套命名空间，避免命名冲突
		* 模块系统：每个文件是一个模块，可独立编译
		* 项目定义：通过 .xproj 文件管理依赖、编译选项和目标
		* 多依赖导入：通过 .xproj 文件中的依赖配置管理

3. 语法示例
	1. Hello World
	```cpp
	import "std.io" as io;

	namespace hello {
		function main() -> int {
			io.println("Hello, xlang!");
			return 0;
		}
	}
	```

	2. 类与接口
	```cpp
	import "std.math" as math;

	namespace shapes {
		interface Drawable {
			function draw();
		}

		class Shape {
			var x: int;
			var y: int;
			
			construct(x: int, y: int) {
				this.x = x;
				this.y = y;
			}
			
			function area() -> float;
		}

		class Circle : Shape, Drawable {
			var radius: float;
			
			construct(x: int, y: int, radius: float) {
				super(x, y);
				this.radius = radius;
			}
			
			function override area() -> float {
				return math.pi * radius * radius;
			}
			
			function override draw() {
				io.println("Drawing circle at (" + x + ", " + y + ")");
			}
		}
	}
	```

	3. 枚举
	```cpp
	namespace result {
		enum T {
			None,
			One,
			Two,
		}
	}
	```

	4. 模板函数
	```cpp
	namespace collections {
		template list<T> {
			function push(item: T) {
				items = append(items, item)
			}

			function pop() -> T {
				return items[len(items) - 1]
			}

			var items: T[]
		}
	}
	```

	5. 导入
	```cpp
	import "std.io" as io
	import "std.list" as list
	import lib "static:libname" as cslib
	import lib "dynamic:libname" version ">=7.68.0" as cdlib
	```

4. 编译与执行模型
	1. 编译流程
	```text
	源代码 (.x) 
		→ 词法分析/语法分析 
		→ AST 
		→ 语义分析/类型检查 
		→ HIR (High-Level IR) 
		→ LLVM IR 优化 
		→ 字节码生成器 
		→ 自定义字节码 (.xb)
	```

	2. 执行模式
		1. 解释执行
			* 运行时加载 .xb 文件
			* 基于栈的虚拟机逐条解释指令
			* 支持断点调试和热重载
		2. JIT 编译
			* 运行时分析热点代码（方法/循环）
			* 将字节码翻译为 LLVM IR
			* 通过 LLVM 优化并生成机器码
			* 缓存编译后的代码供后续调用

	3. 链接策略
	```text
	模块 A       ─┐
	模块 B       ─┼-> 运行时加载器 -> 内存中组合 -> 执行
	C 动态库 ─────┘
	C 静态库 -> 链接到运行时可执行文件 -> 加载到FFI
	```

5. 字节码设计
	1. 指令集架构
	基于栈的虚拟机，定长指令（4字节）：

	| 指令码 | 助记符 | 操作数 | 描述 |
	| :--- | :--- | :--- | :--- |
	| **0x01** | PUSH | 4字节常量索引 | 压入常量 |
	| **0x02** | POP | - | 弹出栈顶 |
	| **0x03** | ADD | - | 加法 |
	| **0x04** | CALL | 4字节方法索引 | 调用方法 |
	| **0x05** | RET | - | 返回 |
	| **0x06** | JMP |  4字节偏移量 | 无条件跳转 |
	| **0x07** | JMP_IF |  4字节偏移量 | 条件跳转 |
	| **0x08** | LOAD |  2字节局部变量 | 加载局部变量到栈 |
	| **0x09** | STORE |  2字节局部变量 | 栈顶存储到局部变量 |
	| **0x0A** | NEW |  4字节类型索引 | 创建对象 |
	| **0x0B** | GC_ALLOC |  4字节大小 | 分配GC内存 |

	2. 字节码文件格式
	```text
	NEXB header (4字节魔数: 0x4E455842)
	版本号 (4字节)
	标志位 (4字节)
	常量池大小 (4字节)
	常量池数据
	类型表大小 (4字节)
	类型表数据
	方法表大小 (4字节)
	方法表数据
	代码段偏移 (4字节)
	代码段大小 (4字节)
	代码段数据
	调试信息段 (可选)
	```

6. 运行时设计
	1. 运行时组件
		* 字节码加载器：验证并加载 .xb 模块
		* 内存管理器：分代式 GC，包含年轻代和老年代
		* 解释器：执行字节码的主循环
		* JIT 编译器：基于 LLVM 的动态编译模块
		* FFI 桥接层：封装 C 函数调用约定

	2. 垃圾回收
		采用分代收集算法：
		* 年轻代：复制收集器（Survivor 空间）
		* 老年代：标记-压缩收集器
		* 写屏障：记录跨代引用
		* GC 根：栈引用、全局变量、寄存器

	3. C 互操作
		```c
		// C 头文件示例
		typedef struct {
			int x;
			int y;
		} Point;

		void draw_point(Point* p);
		```

		```cpp
		// x 绑定
		import lib "static:graphics" as graphics;

		struct Point {
			x: int;
			y: int;
		}

		function draw_point(p: Point) -> void {
			graphics.draw_point(&p)
		}
		```

7. 项目配置
	1. .xproj
		```toml
		[project]
		name = "my-app"
		version = "0.1.0"
		sources = "./src/"

		[build]
		type = "module"  # 或 "executable"
		arch = ["x86_64", "arm64"]
		platform= ["linux", "windows", "macos", "android", "ios"]

		[dependencies]
		directories = ["", ""]
		std = { git = "https://github.com/x-lang/std", tag = "v1.0" }
		http = { url = "https://example.com/modules/http" hash = "a7f3c8e2b9d1f4e6a2c5b8d0e3f1a4c7b9e2d5f8a1c4e7b0d3f6a9c2e5f8b1" }
		```

8. 工具链
	* xcompiler：编译器, 将.x源文件编译为.xb字节码模块
	* xbuild: 项目构建，处理依赖和链接
	* xdbg: 调试器，支持断点、单步执行和变量查看
	* xfmt: 代码格式化工具
	* xlsp：语言服务器协议支持

9. 设计哲学
	* 可预测性：静态类型确保编译时捕获错误
	* 灵活性：解释执行便于快速迭代，JIT 编译保证性能
	* 模块化：本地与远程导入支持生态系统发展
	* 互操作性：与 C 生态无缝集成
	* 渐进优化：从解释到 JIT 的平滑过渡

10. 未来发展
	* 添加异步/await 支持
	* 实现增量编译
	* 支持 WebAssembly 后端
	* 添加更丰富的标准库
	* 集成包管理仓库
