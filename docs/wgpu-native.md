# wgpu-native 接入设计

状态：开发方案，尚未实现。2026-12-07。

决定：保留 CUI 的 C99 控件、布局、输入和绘制数据，通过 **wgpu-native 的 C API** 增加可选 GPU 后端。先覆盖 Linux/X11/Vulkan 与 macOS/Cocoa/Metal，再按实际需求扩展。执行顺序见 [开发路线](wgpu-roadmap.md)。

## 1. 范围与证据

本方案基于 fork `master` 的 `b0d96434ab9b755893e3a6217b271794d395c622`。下表为 **Inferred：源码阅读结论，未运行新后端**；链接指向已有文件，行号对应此基线。

| 已有机制 | 源码依据 | 接入决定 |
|---|---|---|
| 纹理接口只有创建、更新、销毁 | [cui.h](../include/cui/cui.h):160 | 原样实现，不扩接口 |
| 六种 shading mode、64 字节顶点、32 位索引、有序 draw command | [cui.h](../include/cui/cui.h):5469；[渲染约定](rendering.md) | 原样消费，不改组件和顶点格式 |
| GPU 后端已有 5 个公共入口 | [cui_render.h](../include/cui/cui_render.h):98 | 复用 `cui_gpu_*`，不新增另一套公共 renderer API |
| app 已有 GPU 选择、纹理绑定和销毁路径 | [cui_app.c](../src/platform/cui_app.c):14、104、187 | 接入已有 GPU 槽位 |
| X11 已提供 Display、Window 和像素尺寸 | [cui_app_x11.c](../src/platform/cui_app_x11.c):513 | 借用现有 `cui_x11_window` |
| Cocoa 提供 NSWindow，Metal 后端已有 layer 生命周期示例 | [cui_app_cocoa.m](../src/platform/cui_app_cocoa.m):481；[cui_render_metal.m](../src/render/cui_render_metal.m):243、300 | 增加小型 Objective-C surface helper |
| app 无条件把 GPU render 记为已呈现 | [cui_app.c](../src/platform/cui_app.c):312、369 | 增加私有结果反馈及重试调度 |
| 安装包另行生成依赖与 pkg-config 信息 | [CMakeLists.txt](../CMakeLists.txt):337、361 | 同时验证安装后的消费者 |

**Unverified（本次未复测）：**项目所有者已报告 GPUI/GPUix 的 wgpu 路线在 RK 上运行成功。这是选择 wgpu-native 的实际背景，不代表 CUI 新后端、RK3572 上的玻璃性能或所有平台已验证。

本次分支只增加设计与路线文档。编译、ctest、GPU 窗口及设备测试：**not run**。未来实施的通过条件列在路线文档中。

## 2. 最小架构

```text
CUI 控件 / 布局 / 字体 / 输入              不变
                  ↓
cui_draw_data + cui_renderer_iface         不变
                  ↓
cui_gpu_* 的 WGPU 实现                     新增，C99
                  ↓
wgpu-native C API                         外部依赖
                  ↓
Linux Vulkan / macOS Metal
```

一个构建最多选择一个 `cui_gpu_*` 实现。`CUI_WGPU` 与 `CUI_VULKAN`、`CUI_METAL`、`CUI_D3D12` 互斥；GL 和软件 renderer 继续存在。无需引入 GPUI、GPUix、Bun、应用 Rust bridge、通用 render graph 或后端插件系统。

第一版不改 `cui_ctx`、`cui_vertex`、`cui_draw_cmd`、`cui_renderer_iface` 或 renderer enum；不迁移原有后端，不合入另一个圆角裁剪提案。新增外部依赖仅存在于显式启用的 fork 构建，默认构建仍保持原有依赖范围。

## 3. 依赖与构建

### 固定一个 C API 和库版本

初始候选是 [wgpu-native v29.0.1.1](https://github.com/gfx-rs/wgpu-native/releases/tag/v29.0.1.1)，源码提交 `6aed50955d934ac36049ba8d002034841633ae02`。本次读取了该 tag 的 [Cargo.lock](https://github.com/gfx-rs/wgpu-native/blob/v29.0.1.1/Cargo.lock)：`wgpu-core`、`wgpu-hal`、`wgpu-types` 均锁在 **29.0.3**；其 `webgpu-headers` 子模块为 `673658bc2bd70ec39fc55ebe6bb0173cf6d0a603`。这是 **Inferred：依赖文件核查**，不是构建验证。

因此，已有针对 wgpu-hal 29.0.4 的 Mali 适配不能直接算作此发行包已有能力。第一步比较 acquire 行为；若仍需修复，在外部依赖包内移植最小补丁并固定该包版本，不把驱动分支塞进 CUI 控件。若选择更新底层依赖，要连同 lock、头文件、构建产物一起验证，不能只替换一个 `.so`。

### CMake 契约（拟新增，当前不可用）

- `CUI_WGPU=OFF`：不查找 wgpu-native、不调用 Cargo、不下载、不增加链接依赖。
- `CUI_WGPU=ON`：通过 `WGPU_NATIVE_ROOT` 指向已经准备好的 SDK，包含匹配的 `webgpu.h`、`wgpu.h` 和目标平台库。缺失或平台不支持时配置失败。
- 第一版接入外部 **共享版 wgpu-native**，可同时供静态或共享 CUI 链接；不同时承担 Rust staticlib 的各平台系统链接清单。需要全静态交付时再增加独立支持。
- 新增小型 `FindWgpuNative.cmake`，创建 `WgpuNative::WgpuNative` imported target。CUI 的公开头文件不暴露 WGPU 类型。
- CMake 安装导出须在消费者侧重新找到该 target；不把开发机 SDK 绝对路径作为交付方案。pkg-config 的动态/静态 CUI 消费方式和共享依赖搜索路径也必须闭合。
- SDK 由外部流程构建、校验和打包；CUI 构建不隐式拉取源码或编译 Rust。ARM64 的架构、glibc、驱动 loader 与运行时库路径属于交付验收。
- WGSL 保留一份源文件，CMake 构建时嵌入生成的私有头文件；不在运行时依赖工作目录寻找 shader，不提交重复生成件。
- 第一版只支持 CMake 多文件构建。现有 amalgamation 本就只收 GL/软件 renderer（[amalgamate.py](../tools/amalgamate.py):47），暂不扩展它，也不宣称单头模式支持 WGPU。

拟用命令，仅在实现完成后有效：

```sh
cmake -S . -B build-wgpu -DCUI_WGPU=ON -DCUI_PLATFORM=x11 \
  -DWGPU_NATIVE_ROOT=/path/to/target-sdk
cmake --build build-wgpu
CUI_RENDERER=wgpu ./build-wgpu/examples/hello
```

macOS 将平台改成 `cocoa`，使用对应 SDK。项目代码仍可使用已有 `.renderer = CUI_RENDERER_GPU`。保留 `CUI_RENDERER=gpu`，新增名称别名 `wgpu`；`AUTO` 的默认选择不变。

## 4. 文件与职责

| 文件 | 计划改动 |
|---|---|
| `src/render/cui_render_wgpu.c`（新） | 设备、surface、纹理表、buffer、pipeline；实现 create/destroy/iface/render/render_capture |
| `src/render/cui_render_wgpu.wgsl`（新） | 移植既有六种 shading mode，不顺带重新设计材质 |
| `src/render/cui_wgpu_internal.h`（新） | renderer/platform 间小型私有声明：frame result、Cocoa layer helper；不进入公共 API |
| `src/render/cui_wgpu_cocoa.m`（新） | NSWindow → CAMetalLayer，尺寸/scale 更新、失败回滚和释放 |
| `src/platform/cui_app.c` | 注册 WGPU 名称，显式选择的失败处理、帧结果/重试和截图接入 |
| `src/platform/cui_platform.h` | 必要的私有重试截止时间/状态；复用已有 `gpu` 指针 |
| `CMakeLists.txt`、`cmake/FindWgpuNative.cmake`（新） | 开关、互斥、SDK 查找、shader 嵌入、链接与安装导出 |
| `include/cui/cui_render.h`、`include/cui/cui_app.h` | 更新支持范围和选择方式的注释，公共结构不变 |
| `tests/`、`docs/rendering.md`、`docs/platform.md`、`CHANGELOG.md` | 定向验证及实现完成后的使用说明 |

初始不修改 X11 窗口代码：现有入口已足够。只有实际 surface/visual 验证发现不兼容，才局部调整 visual 选择。Cocoa helper 参考原 Metal renderer 的语义，不复制它的设备、shader、资源池实现。

## 5. 绘制、资源与窗口契约

### 与已有 CUI 一致

- 使用 `sizeof(cui_vertex)` / `offsetof` 定义 vertex layout，颜色用 `Unorm8x4`，索引用 `Uint32`。按原顺序提交 commands，不按纹理重排透明内容。
- 实现全部六种模式，包含字体 R8 覆盖、圆角边框、阴影、RGBA 图片、实色和 dither。texture=0 解析为 `dd->font_atlas`。
- scissor 使用像素坐标、左上原点；floor 起点、ceil 终点，再与 framebuffer 相交，空区域跳过。WGSL 投影处理坐标方向，不沿用 GL 的 scissor Y 翻转。
- 输入颜色保持现有约定，shader 输出预乘 alpha，混合为 `ONE / ONE_MINUS_SRC_ALPHA`。纹理线性采样、clamp-to-edge。
- 优先选 surface 支持的 BGRA8/RGBA8 **非 sRGB attachment 格式**以匹配当前渲染数值；不顺手“修正”全库色彩空间。如果只有 sRGB attachment 可用，要有明确的转换及对照结果，不能静默双重编码。
- 字体及图片用现有三回调管理。`cui_texture` 表示本 renderer 的槽位，0 保留；外部裸 WGPUTexture 不直接塞进该整数。
- 顶点/索引 buffer 按容量增长并复用；纹理 view、sampler、bind group 不逐 draw 重建。不预先加多线程录制、动态管线编译或通用缓存系统。
- `texture_update` 尊重矩形、stride 和 R8/RGBA8。普通上传优先 queue write；buffer-to-texture copy 的行对齐规则不能机械套到所有写入 API。跨帧上传、destroy/release 与 GPU 在途引用的顺序按固定版本约定处理。

### 初始化与生命周期

Linux 通过 `cui__plat_x11_window()` 获得 Display 和 Window；`cui__plat_native()` 只有 Window 数值，不能替代它。macOS 使用 NSWindow，主线程创建/绑定 CAMetalLayer；配置尺寸使用 framebuffer 像素，更新 Retina scale。窗口在整个 surface 生命周期保持有效。

请求兼容该 surface 的 adapter/device，RK 首批明确走 Vulkan，macOS 走 Metal。按实际 limits/features 请求所需能力，不引入 compute 前置条件。保留 `CUI_GPU` adapter 名称选择约定，打印最终 adapter/backend；显式要求 WGPU 时，创建失败返回失败，不悄悄落到 GL 或软件。其他 renderer 的原有回退行为不变。

初始化回调必须检查状态，不能照搬示例中的“发起请求后立即 assert 已完成”。固定版本的 callback mode、事件推进及有限等待要先验证；回调仅记录结果，涉及 UI 的处理回到 app 线程。销毁前注销或完成回调，使 userdata 不指向已释放 renderer。

部分初始化失败须释放已建 WGPU 对象，Cocoa 恢复此前 view/layer 状态。正常销毁沿用现有顺序：CUI 释放纹理 → renderer 释放资源及 surface → 窗口关闭。无需改变组件生命周期。

## 6. 超时、重配与截图

公开 `cui_gpu_render()` 继续返回 void。WGPU 私有状态使用 `presented / retry / suspended / fatal`；在 `cui_app.c` 的 WGPU 分支处理，不改变其他 GPU 实现。

| 情况 | 行为 |
|---|---|
| 正常提交并 present 成功 | 才更新 `presented_once`、`last_present`，清除重试和 `force_present` |
| acquire Timeout | 跳过本帧，保留待呈现状态，安排有限频率重试；不重新 configure |
| Outdated / 可恢复的 surface Lost | 释放当次 surface texture，按最新非零尺寸做一次恢复尝试；失败后延迟重试，不在单帧内无限循环 |
| 已知零尺寸 / 最小化 | 进入 suspended，不 configure/acquire，清除 acquire 重试截止时间；让窗口事件驱动恢复，暂停时间不计入恢复失败预算 |
| device lost / 内存或不可恢复错误 | 记录明确错误并停止本次运行；不偷偷重建所有纹理或切软件 |

重试截止时间在下一次 acquire **之前**检查，并优先于共享循环的 `!presented_once` / `cui_needs_redraw` 分支。等待使用 `cui__plat_wait`，继续处理输入；只有 `cui_request_wakeup` 不够，首帧未呈现会绕过它。

零尺寸还要在 app 层现有的提前 return 之前设置 suspended，因为此时 renderer 根本不会被调用。首次呈现之前的 suspended 也必须压过 `!presented_once`，只等待窗口恢复事件；恢复后请求首帧。仅明确的尺寸/窗口状态触发 suspended，普通 Timeout 不等于窗口隐藏。正常 idle 不增加固定 poll。将重复恢复限制在有界次数/时间内，超过后明确失败；具体阈值由目标设备恢复实验确定。

Mali 的 `VK_NOT_READY → Timeout` 兼容属于 wgpu-hal 层：CUI 只处理 C API 的 Timeout。不得仿照某个示例把所有 Timeout 都当作交换链过期。

`cui_gpu_render_capture()` 继续返回 bool，输出 tightly packed、top-down RGBA，并只 draw/present 一次。优先在 surface 支持 `COPY_SRC` 时直接复制到 staging buffer；否则使用捕获专用的离屏目标再显示，不为普通帧永久增加一次全屏拷贝。buffer readback 行按 API 要求对齐（通常 256 字节），回拷时去除 padding 并处理 BGRA → RGBA。map 完成使用有限等待；隐藏/零尺寸/超时返回 false。普通呈现不得等待整条 GPU queue 完成。

## 7. 玻璃效果与本次 backend 的边界

**新增 WGPU renderer 不会自动产生背景模糊或折射。** 基础后端通过后，才在独立阶段增加背景纹理、局部模糊、折射和前景合成。

最小演示先在 WGPU renderer 的测试场景内使用明确背景和单个玻璃区域，不提前修改所有 CUI draw commands。验证次序是：背景写入纹理 → 局部降采样/模糊 → 圆角内偏移采样 → 文字图标。复用同一 device/queue，避免 GPU→CPU→GPU 截图。

将来覆盖真实 CUI 层级时，必须有明确的“在此绘制位置读取此前背景”语义；现有 `cui_draw_data` 没有这种操作，单靠 `cui_gpu_*` 不足以表达。届时另行设计最小的有序效果标记/绘制边界，证明不会被 draw-command 合批跨越；不把背景采样藏进普通圆角 shader，也不事先扩充全库节点、五套后端或 shader DSL。

CUI 负责可复用的绘制与合成机制；应用负责材质参数、形变、层级选择和交互。后续 API 的其他 renderer 行为必须明示，不允许“支持玻璃”的静默假象。

## 8. 尚待实施确认

- 候选 wgpu-native SDK 的 ARM64 构建与既有 Mali 补丁适用性。
- RK3572 的实际驱动/窗口组合；既有其他 RK 设备的运行结果不能替代这项。
- Cocoa WGPU surface 的 resize、隐藏和 layer 失败回滚。
- 同一画面的采样、抗锯齿及颜色差异；不要求不同 GPU 的截图字节完全相等，但要解释可见差异。
- 新 backend 的帧时间、依赖体积、常驻内存，以及后续玻璃 pass 的增量成本。

参考：[wgpu-native](https://github.com/gfx-rs/wgpu-native)、[候选版本 C 示例](https://github.com/gfx-rs/wgpu-native/blob/v29.0.1.1/examples/triangle/main.c)、[固定版本 C 头文件](https://github.com/webgpu-native/webgpu-headers/tree/673658bc2bd70ec39fc55ebe6bb0173cf6d0a603)、[surface 生命周期](https://webgpu-native.github.io/webgpu-headers/Surfaces.html)。接口名称以固定头文件为准，不混用网上最新版本示例。
