# 反比例预算着色器预编译

按用户确认的“开始多编，随后按反比例减少预算”实现。反比例函数用于调度实际 DXC 工作量；HLSL 语法/优化/字节码生成仍由 DXC 完成。

## 曲线与预算单位

第 n 批的连续预算为：

```text
B(n) = Bmin + (Binitial - Bmin) / (1 + n / decay)
并发上限 = max(Bmin, floor(B(n)))
```

默认 Binitial=6、Bmin=1、decay=2。实际上限依次为 `6,4,3,3,2,2,2,2,2,1,...`。保留最低 1 个任务，避免尾部工作无限推迟。剩余任务少于预算时只提交剩余数量。

这里的单位是**并发 DXC 任务数，横轴是批次**；不是 GPU 时间，也不是渲染线程上可抢占的毫秒预算。每批已启动任务正常完成后进入下一批，不中途杀编译进程；失败会等待当前批完成并报告失败，不把它标为成功。

## 已接通

- CMake 的 `rme_rhi_shaders` 使用一份生成清单，预编译当前 36 个 DXIL/SPIR-V 变体。所有现有视口继续从原来的 `rhi_shaders` 路径加载。
- `compile_mme.py` 对实际生成的每个 VS/PS 阶段使用同一预算与缓存，包括 DXC 反汇编恢复后的资源反射；子效果包也走相同实现。
- `.fx` 运行时加载仍调用这份工具，因此同样使用默认反比例预算。其隐藏子进程没有继承 stdout，不应把“主进程没有输出编译日志”当成没执行。
- Ninja 的共享 `rme_shader_precompile` pool 限制一次只运行一个构建期调度器，避免多个 FX 包各自开 6 个进程而把预算叠加。每个包是独立的一条衰减曲线；运行时多个引擎进程之间不做全局调度。
- 旧 GLSL/glslc 路径沿用原构建流程。

正常运行 `build_msvc.bat` 就会启用，无需逐个修改场景。

## 缓存与依赖

本地缓存位于 `out/shader_cache/`，已忽略，不入 Git。

1. DXC 先预处理源码，展开条件 include 和宏；采用 `-P -Fi`，兼容本机两版 DXC。
2. 键包含预处理文本、阶段/入口/目标/宏/编译参数，以及编译器 exe 和相邻 dxcompiler/dxil DLL 的内容 SHA-256。
3. 实际编译使用同一份预处理快照，避免 include 在哈希之后变化而编译了另一个版本。
4. `#line` 仅作为诊断信息，不作为代码身份；生成的 FX HLSL 换临时目录仍可复用。`__FILE__` 等宏若实际改变代码，会被展开文本的内容键捕获。
5. 支持 DXC 行标记中的 UTF-8 八进制转义，中文 include 路径被正确收集；依赖写入 CMake/Ninja depfile。
6. 缓存条目同时封装二进制、必要的反汇编与校验和，原子替换。损坏/截断视为未命中并重建。单个着色器编译失败不会替换它之前的成功输出。

命中缓存时仍需做预处理和依赖检查，省掉的是该变体的代码生成，不代表完全不调用 DXC。当前为 Release 字节码缓存，带调试符号的选项明确拒绝。多作业/多 FX 包的输出不是跨整个构建的事务发布；错误会令构建失败。

## 调整参数

```powershell
# 已配置 build_msvc 后，显式预编译并保存报告
python D:\RollingMesh\tools\shader_precompile.py --manifest D:\RollingMesh\build_msvc\rhi_precompile.json --initial-jobs 8 --min-jobs 1 --decay-rounds 3 --report D:\RollingMesh\out\profiling\shader_precompile\custom.json

# 单独编译一个 FX 包，用同一条预算曲线
python D:\RollingMesh\tools\compile_mme.py D:\RollingMesh\effects\mme\cinematic.fx --output D:\RollingMesh\out\profiling\shader_precompile\cinematic --initial-jobs 6 --min-jobs 1 --decay-rounds 2
```

构建期默认值可通过 CMake cache 调整：`RME_SHADER_WARMUP_INITIAL_JOBS`、`RME_SHADER_WARMUP_MIN_JOBS`、`RME_SHADER_WARMUP_DECAY_ROUNDS`。运行时 `.fx` 加载使用工具默认值；离线预编译 `.rmefx` 包可指定参数后直接加载包。

静态报告为 `build_msvc/rhi_precompile_report.json`，含每批连续预算、实际批次任务数、每个变体的依赖/键/字节码摘要，以及编译数/命中数/耗时。每个 FX 包写 `shader_precompile.json`。

## 验证

- `tools/test_shader_precompile.py`：8 项测试，包括曲线单调下降与最低预算、并发上限、失败收尾、真实 DXC 冷/热缓存、中文 include 和宏失效、输出目录迁移、反汇编恢复、损坏重建、失败保留旧字节码及阶段/编译器身份隔离。
- 完整引擎 CTest：33/33 通过；已有 Vulkan/D3D12 粒子、MME、MRT 与预览 GPU 用例继续通过。
- 36 个 RHI 变体在全新缓存上冷编译 36 个，再运行命中 36 个、代码生成 0 个；两次字节码摘要完全一致。本机一次测量约 1.516 / 0.496 秒，包含预处理、进程与磁盘成本，不是整体引擎启动或 GPU 帧时统计。
- cinematic FX 换输出目录后命中 16/16 个阶段变体，包含需要反射的反汇编缓存。
- 两视口 × Vulkan/D3D12，实际从 `.fx` 运行时编译入口加载，开启材质效果与 Sparks，16 帧验证错误均为 0。跨后端截图各通道平均绝对差小于 0.00001（8 bit 色值）。

证据保存在 `out/profiling/shader_precompile/` 和 `out/profiling/skeleton/shader_ctest.log`。

## PSO 边界

当前预编译产物是 DXIL / SPIR-V。驱动在创建完整管线状态时仍可能执行设备相关编译，因此不能据此承诺完全消除首次使用卡顿。本轮没有实现 `VkPipelineCache`、D3D12 PSO library 或渲染帧内的异步 PSO 预热。

参考：[Khronos 管线管理](https://docs.vulkan.org/samples/latest/samples/performance/pipeline_cache/README.html)、[微软 D3D12 PSO cache 示例](https://learn.microsoft.com/en-us/samples/microsoft/directx-graphics-samples/d3d12-pipeline-state-cache-sample-win32/)。
