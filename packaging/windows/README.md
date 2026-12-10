# Windows 安装包

`xlang-tools-<版本>-windows-x64.msi` 为当前用户安装 `x`、`xb`、`xc`、`xd`、`xf`、`xl` 和标准库。安装向导的目标文件夹页面可以更改安装目录。首次安装默认使用 `%LOCALAPPDATA%\Programs\xlang`，升级时默认沿用上次的目录。安装程序会把所选目录下的 `bin` 加入用户 `PATH`。可在 Windows 的「已安装的应用」中卸载 xlang Tools。

静默安装可以通过 `INSTALLFOLDER` 指定目录。

```powershell
msiexec.exe /i .\build\xlang-tools-0.0.1-windows-x64.msi /qn INSTALLFOLDER="D:\Developer Tools\xlang"
```

## 配合 VS Code

安装 MSI 后完全退出并重新打开 VS Code，让它读取更新后的 `PATH`。安装 [xlang 扩展](../../plugins/vscode/README.md)，打开有入口函数的 `.x` 文件，设置断点后按 F5。工具路径也可以通过 `xlang.xlPath`、`xlang.xcPath` 和 `xlang.xdPath` 显式配置。

此包使用基础 Release 配置，适用于语言服务器、解释执行和源码调试。LLVM JIT/AOT、C FFI 和依赖外部网络库的协议选项属于可选构建功能。

## 生成安装包

使用 Visual Studio 2022 的 x64 C++ 工具链、CMake 和 WiX 5。如果尚未安装 WiX，可在仓库根目录使用 .NET SDK 安装到构建目录。

```powershell
dotnet tool install wix --tool-path ./build/installer-tools/wix --version 5.0.2
```

然后在仓库根目录构建和打包。

```powershell
cmake -S . -B build/windows-installer/release -G "Visual Studio 17 2022" -A x64 -DCMAKE_POLICY_DEFAULT_CMP0091=NEW -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded
cmake --build build/windows-installer/release --config Release
.\packaging\windows\build-msi.ps1
```

安装包输出到 `build`。脚本依次在 `PATH`、仓库的 `build/installer-tools/wix` 和 `%USERPROFILE%\.dotnet\tools` 中查找 WiX。可用 `-WixExecutable` 直接指定要使用的 `wix.exe`。首次打包时，脚本会从 NuGet 下载与 WiX 版本匹配的界面扩展并缓存在构建目录下。打包脚本从 CMake 的 `xlang_tools` 安装组件提取工具和标准库。
