# Agent 驱动的 MCU 界面

Agent 在上位机或服务端运行。设备固件通过 C99 模块 `LVGLPlus::a2ui` 接收 A2UI 1.0 信封，生成内存中的 Plus 页面和模型 XML，并交给原生加载器与 LVGL 渲染器。数据更新通过 SDK 信号刷新控件。输入事件携带触发控件 ID、UTC 时间、动作名，以及点击时解析的上下文。设备可以使用已有的 UART、WebSocket 或消息队列传输完整信封。[A2UI 1.0 规范](https://a2ui.org/specification/v1.0-a2ui/) · [MCU Catalog](../../examples/a2ui/catalog.json)

### 支持范围

| 项目 | 当前行为 |
| --- | --- |
| Catalog | `urn:lvglplus:a2ui:mcu:1`。Column、Row 使用 LVGL flex，Text 支持静态文本与绑定。Button 使用一个 Text 子组件和一个 event。Slider 是双向绑定的 0–100 整数控件。 |
| Surface | 每个会话管理一个活动 surface。`createSurface` 可内联组件和数据，也可先创建再分批下发。根组件固定为 `root`。 |
| 布局更新 | `updateComponents` 按 ID 整体替换对应组件。前向引用补齐后才挂载新树。错误、循环或挂载失败时当前界面仍可操作。 |
| 数据模型 | `updateDataModel` 采用绝对 JSON Pointer，支持转义、嵌套对象、已有数组、替换和 null 删除。仅更新数据时保留 LVGL 对象。Text 绑定字符串，Slider 绑定整数。 |
| 回传 | `action.event.context` 支持标量和绝对路径绑定。可用 `sendDataModel` 附带当前完整模型；校验失败且能识别 surface 时回传 `error`，供 Agent 修正。 |
| 预算 | 每条入站信封最多 16 KiB，每个会话最多 64 个组件，树深最多 25 层，路径最多 127 字节，单个显示字符串最多 255 字节。组件集合和模型各有 32 KiB 序列化上限。峰值 RAM 还包含 JSON 树、替换期间的新旧视图、LVGL 和 BSP 缓冲。 |
| 扩展 | 此 Catalog 未实现 Basic Catalog 的全部组件、函数调用、模板列表、多表面合成或 A2A 传输栈。Agent 应先读取设备公布的 Catalog。 |

### 在本机运行往返示例

先按[固件内置 XML 引擎](embedding.md#固件内置-xml-引擎)准备 LVGL、Expat 和 cJSON。在仓库根目录执行：

```sh
cmake -S . -B build/a2ui -DLVP_SOURCE_ENGINE=ON -DLVP_SOURCE_BACKEND=native \
  -DLVP_A2UI=ON -DLVP_EXPAT_DIR="$PWD/.deps/expat/expat"
cmake --build build/a2ui --target lvp_a2ui_test lvp_a2ui_host -j
ctest --test-dir build/a2ui -R a2ui --output-on-failure
python3 examples/a2ui/agent.py </dev/null | \
  build/a2ui/lvp_a2ui_host --tap level --tap apply --out build/a2ui/controls.ppm
```

最后一条命令生成界面、通过 LVGL 指针输入点击滑块与按钮，并打印设备回包。双进程测试将回包继续送给 Agent：初始值 40，点击滑块后变为 50，点击 Apply 回传 50，Agent 将状态文字更新为 “Applied level 50”。测试比较更新前后的帧缓冲。

### 在 ESP32-S3 上接入

仓库包含完整 ESP-IDF 示例。已使用 ESP-IDF 6.1 和 ESP32-S3 工具链构建应用镜像、引导程序与分区表。默认 240×240 内存显示使用 8 行 RGB565 绘制缓冲，默认 flush 只确认传输完成。接实屏时由 BSP 覆盖 `lvp_a2ui_board_display()`，返回已经注册 LCD flush 和触摸输入设备的 `lv_display_t *`。所有 LVGL 和会话调用由同一 UI 任务执行。产品 BSP 应将系统时间同步到 RTC 或 SNTP。

```sh
# 在已激活 ESP-IDF 的 shell 中，从仓库根目录运行
idf.py -C examples/a2ui/esp32 -B "$PWD/build/a2ui-esp" \
  -D SDKCONFIG="$PWD/build/a2ui-esp/sdkconfig" -D IDF_TARGET=esp32s3 build
```

固件启动后，上位机通过串口发送 `?a2ui` 握手，确认 Catalog 后开始传输。Agent 到设备每行一个原始 A2UI 信封。回程使用示例传输包装 `{"message":{...},"metadata":{...}}`，将 action 或 error 与能力、数据模型元数据分开。串口参数默认为 115200。保持串口由当前 Agent 独占，避免与 IDF monitor 抢占。

```sh
# 使用安装了 pyserial 的 Python，替换为实际串口
python3 examples/a2ui/agent.py --serial /dev/ttyUSB0
```

带自然语言指令时，Agent 从环境读取 `A2UI_ENDPOINT`（完整 chat/completions URL）、`A2UI_MODEL` 及可选的 `A2UI_API_KEY`。端点需支持 JSON object 响应模式。模型收到 MCU Catalog、用户指令和后续动作，可创建界面或返回增量更新；每次交互最多尝试修正三次设备反馈的错误。无 prompt 时运行自包含的滑块示例。凭证只存在于上位机进程。

```sh
python3 examples/a2ui/agent.py --serial /dev/ttyUSB0 \
  --prompt '生成一个亮度设置界面，提供滑块和确认按钮；确认后显示当前值。'
```

### 在其他 MCU 上嵌入

将 `LVGLPlus::a2ui` 链接到现有工程。创建 `lvp_a2ui_config`，填入显示尺寸、挂载回调、时间回调和发包回调，调用 `lvp_a2ui_create`。挂载回调可直接使用 `lvp_ui_present(&view, context, display)`；传入板级 display 时复用其绘制缓冲。网络或串口任务将完整帧投递给 UI 线程，后者调用 `lvp_a2ui_receive`。发包回调返回前应复制数据，异步发送在传输任务中完成。会话拥有模型生命周期，UI 线程调用 `lvp_a2ui_destroy` 时同步卸载视图。接口见 [lvglplus_a2ui.h](../../sdk/include/lvglplus_a2ui.h)。

### 验证边界

原生测试覆盖布局分片、数据更新、双向输入、节点循环、候选视图挂载失败、删除与回传。ASan/UBSan 运行交互测试。WASM 执行 A2UI 状态测试，Cortex-M4 链接状态测试 ELF，ESP32-S3 构建 ESP-IDF 固件。串口时序、板端峰值 RAM、屏幕与触摸需要在目标板验收。模型端点适配器通过本地 HTTP 测试服务验证，两阶段模型应答在测试中可重复；外部模型推理质量需针对所选模型评估。

可选协议验证使用上游提交 `ccb58b75697926a2dbbb61b5d861f7a4e4889434` 的 Draft 2020-12 schemas。安装 Python 的 `jsonschema` 和 `referencing` 后运行：

```sh
python3 tests/a2ui-schema.py /path/to/A2UI/specification/v1_0/json build/a2ui/lvp_a2ui_host
```
