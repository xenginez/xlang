# 传感器遥测报告

这个项目从文本文件读取温度记录，并行判断告警，再按传感器汇总并输出 JSON。示例包含一份版本为 `1.0.0` 的本地库，应用通过编译后的模块调用统计函数。

| 文件 | 职责 |
| --- | --- |
| [`src/main.x`](src/main.x) | 异步读入数据并串联处理步骤 |
| [`src/input.x`](src/input.x) | 校验传感器名称和整数温度，统计被拒绝的记录 |
| [`src/analyze.x`](src/analyze.x) | 把读数交给独立 VM 并行判断告警，保留输入顺序 |
| [`src/report.x`](src/report.x) | 按传感器分组并序列化 JSON |
| [`metrics/src/lib.x`](metrics/src/lib.x) | 提供公开统计值类型、归约和平均值计算 |
| [`data/readings.txt`](data/readings.txt) | 输入数据，包含正常、告警和格式错误的记录 |

## 构建和运行

从仓库根目录运行以下 PowerShell 命令。程序从当前工作目录读取 `data/readings.txt`，因此运行时进入项目目录。

```powershell
$xb = ".\build\src\xb\Debug\xb.exe"
$x = (Resolve-Path ".\build\src\x\Debug\x.exe").Path
& $xb check examples/telemetry_report/xlang.xproj
& $xb build examples/telemetry_report/xlang.xproj
$module = (Resolve-Path "build/examples/telemetry/telemetry_report.xmod").Path
Push-Location examples/telemetry_report
try { & $x run $module } finally { Pop-Location }
```

## 输入和结果

每行格式为 `传感器 | 温度`，温度是 `-1000` 到 `1000` 的整数摄氏度。空行和以 `#` 开头的注释会跳过。低于 `5` 或高于 `30` 的读数会产生告警。随项目提供的数据包含 7 条有效记录与 2 条格式错误的记录。

```json
{"readingCount":7,"rejectedCount":2,"sensors":[{"name":"north","count":3,"min":18,"max":35,"mean":25,"alerts":1},{"name":"south","count":2,"min":29,"max":32,"mean":30.5,"alerts":1},{"name":"east","count":2,"min":-2,"max":6,"mean":2,"alerts":1}]}
```
