# C SDK 与嵌入式移植

## 生产构建

先运行 `lvglplus generate`，再将生成的 `ui_gen.c/h` 与 `sdk/src/model.c`、`vm.c`、`ui.c`、`graphics.c` 链接到应用和 LVGL。纯生成 C 路径不需要 `package.c`。若不需要图形，也可单独使用 Model/VM/CAN 核心。

```c
#include "lvgl.h"
#include "lvglplus.h"
#include "lvglplus_ui.h"
#include "ui_gen.h"

/* 设备 BSP 已初始化 LVGL、tick、显示和输入。 */
lvp_context *model = lvp_create(&vehicle_schema, NULL);
lvp_ui *view = lvp_ui_attach(model, lv_display_get_default());

/* 在 UI 线程中更新；可通过 batch 合并多个测量。 */
lvp_set_number(model, lvp_find(model, "vehicle.speed"), 42, now_ms, LVP_VALID);
lvp_tick(model, now_ms);
lv_timer_handler();
```

这是集成片段，不是可直接编译的完整 BSP。应用须检查空指针和错误码。屏幕尺寸与生成时 target 一致；应在应用的正常 LVGL 调度中运行，不要让多个线程并发调用 LVGL。

## 两种渲染宿主

- `lvp_ui_create()` 创建内存 framebuffer 和虚拟 pointer，用于 WASM/无窗口原生测试。
- `lvp_ui_attach()` 复用现有设备 display/input，避免再分配测试 framebuffer。设备管理自己的时钟和刷屏。

当前 renderer 使用内置 Montserrat 14/20/28/40/48。自定义 `lv_conf.h` 必须启用用到的字体与控件。项目测试配置启用 PNG/stdio 文件系统；真实 MCU 可以按资源路径实现自己的 LVGL FS。不是所有设备都应照搬桌面配置。

## SDK 生命周期

创建顺序：schema → Context → UI。销毁顺序反向：UI → Context → schema/package。生成 schema 是静态常量；动态包 storage 在所有引用释放后才能销毁。

Model 字符串复制到自身 256 字节缓冲；外部临时字符串不需要保持存活。Observer 由 SDK 分配，可显式解除；UI 解绑由 UI 销毁负责。Context 不得在订阅回调中销毁。

## HAL、分配与线程

HAL 可提供配对 allocate/deallocate、lock/unlock、log 和 queue_capacity。默认使用 calloc/free，适合桌面；MCU 可使用自有内存池。队列由调用者锁保护，不假定 C99 原子操作。无锁 HAL 只适用于单线程或调用方已经串行化的环境；不能从 ISR 中调用普通互斥锁版 `lvp_post`。

`lvp_set_*`、batch、订阅、命令和 UI 生命周期属于 UI 线程 API。只有 `lvp_post` 和 `lvp_stats` 在正确 HAL 保护下可跨线程。

## 数据适配器

`lvp_adapter_register/start/stop` 注册和管理非阻塞适配器；vtable 包含 start、poll、stop，最多 8 个。poll 由 UI tick 调用，后台接收线程通过 `lvp_adapter_publish` 写入有界队列。适配器显式报告 CONNECTING/CONNECTED/FAULT 状态，查询接口提供 received/dropped/errors。

适配器必须在接收线程启动前完成注册。停止适配器时先隔离其队列世代，再调用 stop；stop 必须停止并 join 后台线程。重新启动不会消费上个世代残留的测量/事件；取消的条目计入 dropped。插件负责标记自己拥有的信号离线，不应调用全局断线接口使其他源一起失效。

## 命令确认

本地命令由 SDK 设置目标信号；设备命令通过 `lvp_set_command_handler()` 交给应用，返回 PENDING/SUCCEEDED/FAILED。PENDING 后用 `lvp_command_complete(request_id, success)` 确认。最近 32 个请求记录有界保存；待确认槽位不会被覆盖，满时返回错误。应用自行实现设备超时和传输重试。

## 可选动态包

`lvp_package_load()` 使同一个 C SDK 能读取 `.lvp`，解析成功后可以创建 Context/UI。它是当前可测试的底层能力，不包含固件更新、签名验证、存储分区、升级回退或 ABI 迁移。设备使用前必须建立自己的资源/版本/生命周期策略。

## MCU 编译检查

`cmake/arm-none-eabi.cmake` 用于 Cortex-M4 的静态库交叉编译检查，可修改 CPU/FPU 选项适配具体目标。该检查证明核心可编译，不证明任何真实屏幕、CAN 控制器、RTOS 或板卡通过验收。

未指定真机板卡，因此本项目当前不发布“兼容某某 MCU 仪表”的验收声明。后续移植应提交芯片、屏幕、RTOS、工具链、RAM/Flash 和帧率实测记录。


## 声明式应用运行时

新生成文件使用 IR v3 / SDK ABI 2，需重新编译 SDK。`lvp_ui_tick` 同时驱动声明式时钟、定时器、快照与渲染；`lvp_ui_action(view,"right")` 将平台输入映射到 XML 声明的命令，`lvp_command_number(model,"send",2)` 可调用数值参数动作。协议层仅更新 Model 或发送命令，不能持有 LVGL 对象。生成字库需链接并在 UI 创建前调用生成的 `lvp_register_project_fonts`。完整语义、预算和边界见 [声明式规范](declarative.md)。

## 固件内置 XML 引擎

启用 `LVP_SOURCE_ENGINE=ON` 后，默认使用原生 C 后端。设备读取 `plus.project.json`、页面 XML、模型 XML 和可选的 JSONL，直接构造 SDK schema。更改这些文件后重新加载即可更新界面。注册声明、按标签处理元素的方式参考了 [LVGL v9.3.0 的 C 引擎](https://github.com/lvgl/lvgl/blob/v9.3.0/src/others/xml/lv_xml.c)。Plus 的语法、属性表、组件展开和表达式编译器由本项目实现。

### 构建与接入

以下命令从仓库根目录执行，使用项目原有的 LVGL 9.5.0 checkout。构建固件库本身只需要 C 工具链、CMake、Expat 和 cJSON。可将 BSP 的目标平台 Expat 通过 CMake 包提供给构建系统，也可以像下例一样从源码静态链接。

```sh
git clone --depth 1 --branch R_2_11_0 https://github.com/libexpat/libexpat.git .deps/expat
git clone --depth 1 --branch v1.7.19 https://github.com/DaveGamble/cJSON.git .deps/cjson
cmake -S . -B build/source -DLVP_SOURCE_ENGINE=ON -DLVP_SOURCE_BACKEND=native \
  -DLVP_EXPAT_DIR="$PWD/.deps/expat/expat" -DCMAKE_BUILD_TYPE=Release
cmake --build build/source --target lvp_runner lvp_source_reader_test lvp_source_bench -j
build/source/lvp_runner --manifest examples/vehicle/plus.project.json \
  --ui examples/vehicle/dashboard.xml --model examples/vehicle/model.xml \
  --replay examples/vehicle/drive.jsonl --at 3000 --out build/source/vehicle.ppm
ctest --test-dir build/source -R '^source-' --output-on-failure
```

固件链接 `LVGLPlus::source` 和已有渲染适配器。BSP 可用 `lvp_source_load_readers` 对接 Flash、SD 卡或文件系统。每个读取回调向给定缓冲区写入数据，返回读入字节数，EOF 返回 0，I/O 失败返回 -1。XML 直接读入 Expat 的 2 KiB 输入缓冲区；元素和属性暂存在分块分配的工作区内，模型和页面分别编译、释放。加载完毕后仅保留 schema、模型和回放所需状态。已有内存字符串的应用也可以调用 `lvp_source_load`；该入口会复制传入的回放字符串。

使用 `lvp_source_context` 创建 UI。主循环依次调用 `lvp_source_advance` 和 `lvp_ui_tick`。reader 模式按行解析 JSONL 并保留下一帧，单行最大 64 KiB；回放 reader 的生命周期覆盖整个回放。后续行的格式或读盘错误由 advance 返回。文件替换时先创建新 source 和 UI，再释放旧 UI 和 source，此时应预算两个界面短暂共存所需的内存。文件传输沿用设备已有的更新通道。

### 原生语法范围

| 功能 | 支持范围 |
| --- | --- |
| 页面与控件 | 多页面、样式、导航，panel、text、button、bar、slider、arc、switch、image。最高 512 个展开后的节点。 |
| 组件 | 命名组件、单层 use、参数和默认值。属性可用完整的 `${param}` 占位符。 |
| 模型 | number、integer、boolean、string、enum，计算信号、算术、比较、括号和短路逻辑运算，目标赋值命令和按钮事件。 |
| 绑定和回放 | 信号绑定、文本格式、slider/switch 双向更新，JSONL 帧时间、信号时间戳和质量。 |
| 高级工程 | 含 clock、action、collection、repeat、slot 或高级图形指令的工程目前使用 `-DLVP_SOURCE_BACKEND=quickjs`。该后端需 QuickJS-NG v0.10.1 checkout 于 `.deps/quickjs` 和已安装的 pnpm 依赖，仍支持 energy-console。 |

### 加载性能与内存

Apple M5 Pro、Release、固定版本 Expat 2.11.0 和 cJSON 1.7.19。每组预热 1 次，采样 101 次进程 CPU 时间。输入为内存中的清单、XML，不含 JSONL；加载时间含 schema 构建和模型创建。首帧列单独测量 LVGL 创建 UI 至第一次 tick。文件版另外计入打开、读取和关闭文件的 CPU 时间，使用已预热的宿主文件系统。

| 工程与后端 | 加载 P50 | 加载 P95 | 创建 UI 与首帧 P50 |
| --- | ---: | ---: | ---: |
| vehicle，原生 C | 90 µs | 179 µs | 541 µs |
| vehicle，QuickJS | 6,799 µs | 9,612 µs | 472 µs |
| vehicle，原生文件 reader | 108 µs | 155 µs | 425 µs |
| 512 节点，原生 C | 392 µs | 460 µs | 16,977 µs |
| 512 节点，QuickJS | 40,775 µs | 43,512 µs | 16,570 µs |

512 节点负载使用 vehicle 的模型和尺寸，页面包含 511 个引用同一样式的 text。大页面的主要开销已转移到创建 LVGL 对象和绘制。运行 `lvp_source_bench manifest ui.xml model.xml` 可测量自己的项目；加 `--files` 可测量原生文件入口。

单独的 Clang ASan 构建用分配钩子记录一次 vehicle 加载期间新增的活动堆字节。内存输入的原生峰值 39,331 B，加载返回后保留 30,043 B；文件 reader 峰值 48,950 B。QuickJS 内存输入峰值 779,272 B。这些数字不含栈、预读输入、LVGL 对象、显示缓冲和板端 BSP。当前宿主渲染器在 800×480 下另有约 1.56 MiB 像素和绘制缓冲。

原生与 WASM runner 在 vehicle 的 3000 ms 回放点校验了信号、节点树和像素。Cortex-M4/newlib 验证覆盖静态库与最小 ELF 链接；部署时 BSP 需要提供内存分配和 Expat 所用随机源等系统服务。板端加载延迟、总 RAM 和实际显示仍待真机测量。
