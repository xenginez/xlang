# xlang for VS Code

在 VS Code 中编辑和调试 xlang。扩展识别 `.x` 文件，提供语法高亮，并通过 `xl` 提供词法、语法和语义诊断、语义高亮、补全、签名及类型提示。F12 可跳转到同文件或本地导入文件中的函数、变量和具名类型。还可查找工作区引用、查看文档大纲、重命名普通局部变量和参数、跨文件重命名模块声明，以及使用「格式化文档」。调试器由 `xd` 驱动。

## 安装

扩展需要 VS Code 1.82 或更新版本，以及当前仓库构建的 `xl`、`xc` 和 `xd`。扩展优先查找 Windows MSI 的默认安装目录和 `PATH`，再查找工作区的 `install/bin` 和本地构建目录。设置中的工具路径优先于自动查找。

- `xlang.xlPath` 指定语言服务器。
- `xlang.xcPath` 指定编译器。
- `xlang.xdPath` 指定调试器。

设置接受绝对路径、相对于工作区的路径，或 `PATH` 上的命令名。调试需要支持 `xd debug --machine` 的版本。

通过 VS Code 的 **扩展 → 从 VSIX 安装** 导入打包文件。开发时在本目录运行 `npm ci`，然后用 `code --extensionDevelopmentPath=<扩展目录> <工作区目录>` 启动扩展开发宿主。

## 调试

打开并保存一个有入口函数的 `.x` 文件，在行号旁设置断点，然后按 **F5** 选择 **xlang**。扩展会执行 `xc --debug`，在源码旁创建临时模块，以便按原路径加载二进制依赖。会话结束后清理临时模块。也可以直接启动用 `xc --debug` 编译的 `.xmod`。

以下配置可放入工作区的 `.vscode/launch.json`。

```json
{
  "version": "0.2.0",
  "configurations": [
    {
      "type": "xlang",
      "request": "launch",
      "name": "Debug xlang",
      "program": "${file}",
      "stopOnEntry": true
    }
  ]
}
```

`cwd` 可设置被调试程序的工作目录。默认使用工作区目录，独立文件使用程序所在目录。程序输出显示在调试控制台。

支持源码行断点、函数入口断点、暂停、继续和单步。调用栈显示当前暂停的 VM 任务，栈帧显示带命名空间和类名的函数名，变量面板显示参数和已初始化局部变量的源码名。已有的旧模块可以用新版编译器重新生成调试信息。当前调试控制台用于查看输出，程序标准输入在此模式下为 EOF。

## 维护

使用 Node.js 22 或更新版本运行 `npm ci` 和 `npm test`。测试默认查找同一仓库构建的工具，也可通过 `XLANG_TEST_XC` 和 `XLANG_TEST_XD` 指定可执行文件。`npm run package` 生成 VSIX。
