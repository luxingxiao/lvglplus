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
| v1 预算 | 每条入站信封最多 16 KiB，每个会话最多 64 个组件，树深最多 25 层，路径最多 127 字节，单个显示字符串最多 255 字节。组件集合和模型各有 32 KiB 序列化上限。峰值 RAM 还包含 JSON 树、替换期间的新旧视图、LVGL 和 BSP 缓冲。 |
| 扩展 | 此 Catalog 未实现 Basic Catalog 的全部组件、函数调用、模板列表、多表面合成或 A2A 传输栈。Agent 应先读取设备公布的 Catalog。 |

### 已有应用内的回复卡

设备通过能力握手公布两个 Catalog。已有客户端可继续使用 `urn:lvglplus:a2ui:mcu:1`。需要卡片能力的客户端选择 `urn:lvglplus:a2ui:mcu:2`。协议版本仍为 1.0。示例 Agent 通过串口协商 Catalog，标准输入输出默认使用 v1，可传入 `--catalog cards` 选择 v2。[卡片 Catalog 定义](../../examples/a2ui/catalog-cards.json)

| 卡片需求 | v2 用法 |
| --- | --- |
| 亮度下限 | Slider 接受可选整数 `min`、`max`，默认 0 和 100。端点范围 −32767 至 32767，且 min < max。同一路径的 Slider 使用相同范围。路径缺失时控件显示下限，越界数据更新会失败并保留原值。 |
| 主题和字体 | 组件用 `style` 引用一个固件命名的 XML 样式。在样式中设置尺寸、间距、颜色、圆角或注册字体的名称。设置样式后，布局尺寸由预置样式决定。Button 的文字继承 Button 样式，其 Text 子组件只提供文字或绑定。 |
| 阅读和操作区 | 给外层 Column 设置固定高度或 100% 高度。正文 Column 用 `height="0" grow="1" scroll="vertical"`，操作按钮放在正文的兄弟节点中。正文 Text 的样式设为 `width="100%"` 以按宽度换行。 |
| 长回复 | 每个静态 Text 最多 4096 个 UTF-8 字节，可用 `updateComponents` 替换整段。通过路径绑定的字符串仍受核心信号的 255 字节限制。入站帧和 XML 构建缓冲仍有总量限制。 |
| 天气图标 | `Image.asset` 是宿主认可的资源名。宿主回调解析为本地 PNG 路径，例如 `A:weather/sun.png`。若图标已编入固件，可提前调用 `lvp_ui_register_image("A:weather/sun.png", &sun_icon)`。 |

例如，同一条回复可以用如下组件描述一个天气图标、一段中文正文和一个带业务范围的滑块。

```json
{"version":"1.0","createSurface":{"catalogId":"urn:lvglplus:a2ui:mcu:2","surfaceId":"weather","dataModel":{"level":30},"components":[
  {"id":"root","component":"Column","style":"body","children":["icon","forecast","brightness"]},
  {"id":"icon","component":"Image","asset":"sun"},
  {"id":"forecast","component":"Text","style":"reading","text":"今天晴，适合出行。"},
  {"id":"brightness","component":"Slider","min":10,"max":100,"value":{"@path":"/level"}}
]}}
```

宿主用 `lvp_a2ui_create_with_resources` 提供一个本地 `<styles>` 元素和图片名查询函数。比如 `body` 定义宽高和纵向滚动，`reading` 指定宽度和字体。使用中文的固件先通过 `lvp_ui_register_font` 注册覆盖所需字形的字库，再将可用样式和资源名告知内容生成端。未知资源、未知样式或渲染失败均保留当前视图。

已有 Brookesia 或 LVGL 页面可以在 `present` 回调中把首次创建的视图挂到自己的 panel。后续替换沿用同一父容器。会话应先于父容器销毁。通过 `lvp_ui_object(view, id)` 借用的控件指针在替换或卸载后失效。

```c
static int present(void *user, lvp_context *next) {
    screen *s = user; /* 宿主持有 panel 和初始化为 NULL 的 view */
    if (next && !s->view) {
        s->view = lvp_ui_embed(next, s->panel);
        return s->view != NULL;
    }
    return lvp_ui_present(&s->view, next, NULL) == LVP_OK;
}
```

[可运行的宿主集成测试](../../tests/c/a2ui_card.c) 同时演示了字体注册、固件图片、局部挂载和更新失败后的视图保留。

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
