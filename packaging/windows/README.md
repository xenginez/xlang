# Windows 安装包

`xlang-tools-<版本>-windows-x64.msi` 为当前用户安装 `x`、`xb`、`xc`、`xd`、`xf`、`xl` 和标准库。默认目录是 `%LOCALAPPDATA%\Programs\xlang`，安装程序会把其中的 `bin` 加入用户 `PATH`。可在 Windows 的「已安装的应用」中卸载 xlang Tools。

## 配合 VS Code

安装 MSI 后完全退出并重新打开 VS Code，让它读取更新后的 `PATH`。安装 [xlang 扩展](../../plugins/vscode/README.md)，打开有入口函数的 `.x` 文件，设置断点后按 F5。工具路径也可以通过 `xlang.xlPath`、`xlang.xcPath` 和 `xlang.xdPath` 显式配置。

此包使用基础 Release 配置，适用于语言服务器、解释执行和源码调试。LLVM JIT/AOT、C FFI 和依赖外部网络库的协议选项属于可选构建功能。

## 生成安装包

使用 Visual Studio 2022 的 x64 C++ 工具链、CMake 和 WiX 5。在仓库根目录运行以下命令。

```powershell
cmake -S . -B build/windows-installer/release -G "Visual Studio 17 2022" -A x64 -DCMAKE_POLICY_DEFAULT_CMP0091=NEW -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded
cmake --build build/windows-installer/release --config Release
.\packaging\windows\build-msi.ps1
```

安装包输出到 `build`。本地安装的 WiX 可以用 `-WixExecutable` 指定。打包脚本从 CMake 的 `xlang_tools` 安装组件提取工具和标准库。
