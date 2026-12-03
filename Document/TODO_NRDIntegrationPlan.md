# NRD 接入方案（初稿）

路线图 P6 第 5 项（NRD 原生接入）的落地计划。总览见 `TODO_RenderPipelineRoadmap.md`，其决策 4 定的是
"不走 NRDIntegration/NRI，按 `GetInstanceDesc` / `GetComputeDispatches` 走自己的 RHI 与 RenderGraph"。

本文是初稿：**NRD 的形状和引擎的缺口已经用源码核实**，工程量、参数与调优在实施时再逐条确认。文中标
"待确认"的条目是有意留白的，不要在开工前当成结论。

---

## 状态

| 步骤 | 内容 | 状态 |
|---|---|---|
| 0 | 方案调研（NRD 源码 + 引擎源码） | ✅ 完成，结论见 §一 |
| 1 | 引擎：per-Scope 的 bindings 来源 | 已完成（`52173081`） |
| 2 | 引擎：ComputePass 导入外部 PSO 和 layout，支持按 group 数提交 | 接口已实现，待 NRD 集成验证 |
| 2a | 引擎：按帧编排多个 ComputePass（含重复 pipeline） | 方案见 D1，未开始 |
| 3 | 引擎：本地与共享 bindings 隔离 | 已完成（见 D5，`52173081`） |
| 3a | 引擎：按字段提交运行时常量 | 代码已实现，编译与运行验收待补（见 D4） |
| 4 | 信号层（打包、归一化、MV、范围） | 已接入（`8247bf80`） |
| 5 | NRD 系统（instance / pool / settings / 生命周期） | 默认 REBLUR 降噪链已接入（`799a2f12`） |
| 6 | 合成与直通回退 | 默认管线已出图（`5f0b8d90`），高光拖影和方向光阴影的复现结果见第六节 |
| 7 | 构建与依赖（可选 CMake 依赖） | 本地源码的编译和 SDK 打包已验证 |

1~3a 是引擎前置工作，4~6 是 NRD 接入本身，7 只影响构建。

---

## 一、结论

- **每条 NRD dispatch 对应一次 ComputePass 执行，内含一个 Scope 和一个 `DispatchItem`。** 每个 ComputePass 固定使用一个
  compute pipeline。同一 pipeline 的多次执行共用 PSO，全链共用一份 layout。
- **per-Scope bindings、逐字段常量和外部 pipeline 导入接口已实现。** 接下来补齐按当帧 dispatch 顺序编排多个 Pass 的能力，
  见 §三和 D1–D4。
- 不做 bindless，也不改 NRD 源码：NRD 的 shader 按固定寄存器取图（没有索引层），改它属于修改 SDK 本体，
  许可证不授权（见 §五）。

每帧的构建流程

```
NRD GetComputeDispatches → 按列表顺序编排 N 个 ComputePass
  └ 每个 ComputePass 固定使用 pipelines[dispatch.pipelineIndex]
      └ Build → 一个 Scope
          ├ SRV/UAV、逐字段常量 → Scope 自己的 ShaderBindings
          └ .Dispatch(RHI::DispatchGroupCount{gridWidth, gridHeight, 1}) → 一个 DispatchItem
```

---

## 二、NRD 的形状（源码核实）

来源：`Include/NRD.h`、`Include/NRDDescs.h`、`Include/NRDSettings.h`、`Source/InstanceImpl.cpp`、
`Source/Reblur.cpp`、`Source/Relax.cpp`、`Shaders/*.resources.hlsli`、`Source/Denoisers/*.hpp`。

### 2.1 对象与 dispatch

```
instance（一个 view 一份）
 └ denoiser（按 identifier 注册）
    └ pipeline[]（创建时注册，按字节码指针去重）
       └ dispatch（每帧由 GetComputeDispatches 生成，数量随设置变）
```

公共的 `nrd::DispatchDesc` 只有四样东西：

| 字段 | 内容 |
|---|---|
| `pipelineIndex` | 索引 `InstanceDesc::pipelines[]`，每项是一份 DXIL + `resourceRanges` |
| `resources[]` | 扁平的 `ResourceDesc{descriptorType, type, indexInPool}`；先 SRV 段、后 UAV 段，寄存器从 `resourcesBaseRegisterIndex`（=0）连续 |
| `constantBufferData/size` | 该 dispatch 的常量字节（instance 内 arena 的切片）；`MatchesPreviousDispatch` 只是省一次上传的提示 |
| `gridWidth/gridHeight` | 已经是 group 数（NRD 已按各自 `[numthreads]` 换算） |

`InstanceDesc` 给出：两个 space（常量+采样器 / 资源）、CB 寄存器、2 个 static sampler（`NEAREST_CLAMP` s0、
`LINEAR_CLAMP` s1）、入口点 `NRD_CS_MAIN`、permanent/transient 池的 `TextureDesc` 列表、
`descriptorPoolDesc`（每 set 最多 SRV/UAV 数）、`constantBufferMaxDataSize`。

三种不属于降噪链的 dispatch：

- **Clear**：`accumulationMode == CLEAR_AND_RESTART` 时注入到列表最前，每个被写过的资源一条（单 UAV），
  grid 用 rect 或池尺寸。
- **Split screen**：`splitScreen > 0` 时在链尾。
- **Validation**：`enableValidation` 时在最后，写 `OUT_VALIDATION`。

NRD **不做**任何状态转换、屏障、常量上传、池分配。

### 2.2 REBLUR_DIFFUSE_SPECULAR

应用侧要提供 5 张输入 + 2 张输出（+ 可选 validation）：

| 资源 | 格式 | 方向 |
|---|---|---|
| `IN_DIFF/SPEC_RADIANCE_HITDIST` | RGBA16F（.xyz 辐射度，.w 归一化 hitT） | 读，**同时被写成 scratch** |
| `IN_NORMAL_ROUGHNESS` | RGBA8+ / 按编码 | 只读 |
| `IN_VIEWZ` | R16F+ | 只读 |
| `IN_MV` | RG16F+ | 读，**且被改写**（存上一帧 MV） |
| `OUT_DIFF/SPEC_RADIANCE_HITDIST` | RGBA16F（.w = 遮挡或 history 长度） | 写，链中反复读写 |
| `OUT_VALIDATION` | RGBA8 | 可选 |

默认设置（prepass 半径非 0、`maxStabilizedFrameNum=63`）每帧 **7 条**：

| # | 名称 | 读 | 写 |
|---|---|---|---|
| 1 | Classify tiles | `IN_VIEWZ` | `TILES`（transient，R8_UNORM，1/16） |
| 2 | Pre-pass | TILES, NR, VIEWZ, `IN_DIFF`, `IN_SPEC` | `OUT_DIFF`, `OUT_SPEC`, `SPEC_HITDIST_FOR_TRACKING`(t) |
| 3 | Temporal accumulation | TILES, NR, VIEWZ, `IN_MV`, `PREV_VIEWZ`*, `PREV_NR`*, `PREV_INTERNAL`*, `OUT_DIFF`, `OUT_SPEC`, `DIFF/SPEC_HISTORY`*, `DIFF/SPEC_FAST_HISTORY`*, `SPEC_HITDIST`*(ping) | `DATA1`(RG8), `DIFF/SPEC_TMP2`(t), `DIFF/SPEC_FAST_HISTORY`(t), `SPEC_HITDIST`*(pong), `DATA2`(R32_UINT) |
| 4 | History fix | TILES, NR, `DATA1`, VIEWZ, `DIFF/SPEC_TMP2`(t), `DIFF/SPEC_FAST_HISTORY`(t), `SPEC_HITDIST`*(pong) | `OUT_DIFF`, `OUT_SPEC`, `DIFF/SPEC_FAST_HISTORY`* |
| 5 | Blur | TILES, NR, VIEWZ, `DATA1`, `OUT_DIFF`, `OUT_SPEC` | `PREV_VIEWZ`*, `DIFF/SPEC_TMP2`(t) |
| 6 | Post-blur | TILES, NR, `DATA1`, `PREV_VIEWZ`*, `DIFF/SPEC_TMP2`(t) | `PREV_NR`*, `DIFF/SPEC_HISTORY`* |
| 7 | Temporal stabilization | TILES, NR, `PREV_VIEWZ`*, `DATA1`, `DATA2`, `SPEC_HITDIST`*(pong), `DIFF/SPEC_HISTORY`*, `DIFF/SPEC_LUMA_STABILIZED`*(ping) | **`IN_MV`（u0）**, `PREV_INTERNAL`*, `OUT_DIFF`, `OUT_SPEC`, `DIFF/SPEC_LUMA_STABILIZED`*(pong) |

`*` = permanent 池，`(t)` = transient 池，`ping/pong` 每帧由 `UpdatePingPong` 交换 `indexInPool`。

要点：

- **`OUT_DIFF`/`OUT_SPEC` 是链中的 scratch**（`DIFF_TEMP1 = OUT_DIFF_...`），Pre-pass 与 History fix 都写它，
  最后一次写才是结果。所以它必须同时能当 SRV 和 UAV。
- **`IN_MV` 是 inout**：Temporal stabilization 里是 `RWTexture2D<float4>`（u0，`NRD_RESOURCE_IN`），
  NRD 会写回自己 patch 过的 MV。
- 池内容（实例创建时定死）：permanent 13 张（PREV_VIEWZ R32F、PREV_NR 按编码、PREV_INTERNAL R16_UINT、
  DIFF/SPEC_HISTORY RGBA16F、DIFF/SPEC_FAST_HISTORY R16F、DIFF/SPEC_STABILIZED ping/pong R16F、
  SPEC_HITDIST ping/pong R16F）；transient 8 张（DATA1 RG8、DATA2 R32U、SPEC_HITDIST R16F、
  DIFF/SPEC_TMP2 RGBA16F、DIFF/SPEC_FAST_HISTORY R16F、TILES R8U@1/16）。
- 注册 22 个 pipeline 排列（ClassifyTiles 1、HD recon 4、PrePass 2、TA 8、HistoryFix 1、Blur 1、
  PostBlur 2、Stabilization 1、SplitScreen 1、Validation 1），每帧只用 7 条；Clear 另加 2 个。
- 设置改变链：prepass 两个半径都为 0 → 去掉 Pre-pass（6 条）；`maxStabilizedFrameNum=0` → 去掉 Stabilization
  （6 条，Post-blur 换排列直接写 `OUT_*`）。

### 2.3 RELAX_DIFFUSE_SPECULAR

默认 10 条：ClassifyTiles、Pre-pass、Temporal accumulation、History fix、History clamping、A-trous × 5。
（`enableAntiFirefly` 默认 false，所以没有 Copy / Anti-firefly。）

A-trous 有 5 个 binding variant（SMEM / 读 PING 写 PONG / 读 PONG 写 PING / 读 PING 写 OUT / 读 PONG 写 OUT），
5 次迭代的 `passIndex` 序列是 **0,1,2,1,4**：同一个 pipeline 会出现两次，**且不相邻**（中间隔着另一个 variant）。
8 次迭代时 v1、v2 各出现 3 次，对应 `.hpp` 里的 `maxRepeatNum = 3`。

以 5 次 A-trous 为例，两次 v1 dispatch 各自占一个 Pass 执行位置，中间保留 v2。两次 v1 共用同一个 PSO，
各自声明当次的资源和常量。Pass 的执行身份和 pipeline 的缓存身份分别处理，见 D1。

### 2.4 布局差异

22 条 pipeline 只有 10 种 `(SRV, UAV)` 形状；骨架完全一致（2 个 space、`b0` CBV、`s0/s1`、SRV 从 t0、
UAV 从 u0 起）。但**同一寄存器在不同 pass 里语义不同**（例如 `t2` 在 TA 是当前 viewZ、在 Stabilization 是
上一帧 viewZ、在 Split screen 是 diff 辐射度）。所以布局只描述"t_i 是一个 SRV"，语义由 dispatch 的
`resources[]` 按位置决定，不需要换布局。

NRD 两种布局都支持（`DescriptorPoolDesc` 注释）：共享一份并集 layout（推荐），或每 pipeline 独立 layout。

坑：`descriptorPoolDesc.perSet*` 是 `PrepareDesc` 按"唯一 pass 名的**首次**出现"统计的，Post-blur 两个排列
是 3/6 UAV，不能直接信这个数；要最大值得自己遍历 `pipelines[].resourceRanges` 求和。

---

## 三、引擎现状与缺口（源码核实）

### 3.1 已有的

- **本地 bindings 由 Scope 持有**：图从 pass layout 为每个本地 space 创建一个 `ShaderBindings`，
  由 `ScopeBinding` 持有。实际执行的指针与共享组一起放进 `ScopeState.m_bindings[]`。
- **bindings 编译不是缺口**：`CompileShaderInputs` 遍历 `ScopeState` 的指针，挂在哪儿就编哪儿
  （`RenderGraph/RenderGraphCompiler.cpp`）。
- **ComputePass 有一份默认 PSO**：`.ComputeShader()` 在 Pass 上设置一份 `ShaderAsset`，`CompileScopeState` 从所属
  Pass 的 `PassCompiledPSO` 取默认 PSO。执行器按 Scope 绑定该 PSO 和本地 bindings，再提交 `DispatchItem`。
- **支持导入外部 compute pipeline**：`ComputePassBuilder::ImportPipeline(pso, layout)` 为 Pass 提供默认 PSO 和 layout。
  `.Dispatch(RHI::DispatchGroupCount{...})` 直接使用已算好的 group 数。
- **CB 已支持逐字段写入**：图按字段填充 `ShaderBindings`，RHI 按寄存器和字节偏移组装 CB。
  Scope 同时支持 `.Constant(name, value)` 和 `.Constant(name, bytes)`，外部字节块的逐字段适配见 D4。
- **屏障在 Scope 边界**：图从每个 Scope 的附件访问生成前后屏障。每条 dispatch 都有自己的 Scope。
- **space 是 layout 内的索引**，不是全局命名空间。`BuildPassPipelineLayout` 只会把 pass 自己的
  `kPerPassSpaceId` 与 `FindSharedGroupLayout(spaceId)` 里的共享 space 放进一个 layout
  （`Pass/PassBuilder.cpp`）；`Binding/BindingSpaces.h` 也写明 standalone shader 自己编号 space。

### 3.2 缺的

- **多个 Pass 的帧内编排**。现有 Pass 按注册顺序 Build，RenderGraph 按附件依赖建立执行时间线。
  需要让 NRD 当帧的有序列表参与 Build 和排序，并能表达同一 pipeline 的多次执行，见 D1。

### 3.3 为什么不改 NRD 源码（bindless）

NRD 的 shader 按固定寄存器取图，没有"索引"这一层：`NRD_INPUT(Texture2D, float4, gIn_X, t, 1, ...)` 里
寄存器号是编译期字面量，类型逐槽不同（float/float4/uint），也没有 index 参数。`InstanceDesc` 的模型是
"base register + ranges"，即一张连续的表。

要改成 bindless 需要：改 `NRD.hlsli` 的资源声明宏、给每个 pass 的常量加一组 index、按类型分组、把 shader
model 提到 6.6、重编全部排列 —— 等于 fork，且许可证不允许（§五）。收益还是负的：一张表指针（8 字节）比
18 个 index（72 字节）更便宜。

引擎现有的 bindless（`ResourceDescriptorHeap[g_Scope.xxxIndex]`，见 SceneDownsample/Bloom/GTAO/HZB）适合的是
"同一个 shader 访问无界集合"，NRD 是每 pass 固定小集合，用表更自然。

---

## 四、方案

### D1　多个 ComputePass，每条 dispatch 执行一次

- **每个 Pass 固定使用一个 compute pipeline**。NRD 接入层在 Build 前为当帧调用一次 `GetComputeDispatches()`，
  按原顺序为每条记录安排一个 ComputePass。该 Pass 的 `Build` 开一个 Scope，声明这条记录的附件和常量，
  再用 `.Dispatch(...)` 创建普通 `DispatchItem`。Clear、Split screen 和 Validation 也走这套流程。
- **重复 pipeline 有独立的执行位置**。例如列表 `A → B → A` 对应三个 Pass 执行位置，两次 A 共用同一个 PSO。
  现有遍历每帧只 Build 一次已注册的 Pass，Resolve 也按 Pass 身份记录依赖。第一版拟按
  `(pipelineIndex, 当帧出现序号)` 复用独立的 Pass 实体。pipeline 来自运行时的 `InstanceDesc`，需要运行时注册入口。
- **Build 与执行顺序以当帧列表为准**。把 NRD Pass 列表放在信号生产与合成之间，让 Build 和 Resolve 使用同一份帧内顺序，
  保证附件版本按当帧读写次序分配。图通过附件读写生成依赖和屏障。相邻 dispatch 缺少资源依赖时，仍需补显式顺序边，
  以保持 NRD 返回的执行顺序。
- **使用 `.Dispatch(RHI::DispatchGroupCount{gridWidth, gridHeight, 1})`**。NRD 提供的 grid 已经是 group 数，builder 在
  Build 中将它直接写入普通 `DispatchItem`。使用 `ShaderAsset` 的 Pass 仍可用 `.Dispatch(threadCount)` 按反射得到的
  `[numthreads]` 换算 group 数。

### D2　layout：一份并集，手工按 `InstanceDesc` 构建

- space A（常量+采样器）：`b0` CBV 由 D4 的字段描述按字节偏移组成，另有 `s0/s1` static sampler。
  初始化时记录 `constantBufferMaxDataSize`，用来核对 SDK 输出的常量块。
- space B（资源）：一个 SRV 数组 + 一个 UAV 数组，长度为所有 pipeline 的最大值。
  数量按 `pipelines[].resourceRanges` 求，不直接用 `descriptorPoolDesc.perSet*`（§2.4 的坑）。
- 布局由 NRD 系统在 device 初始化后手工建，不经过 `BuildPassPipelineLayout`；`AddShaderInputDescriptors` /
  `AddStaticSamplerDescriptor` / `CreatePipelineLayoutDescriptor` 都是公开 API。
- 待确认：单个超集 layout 是否被所有 pipeline 接受（预期接受：DX12 多余 range 合法，Vulkan 要求 shader 用到的
  是子集，也成立）。开工第一步先打印 `GetInstanceDesc()` 的 `pipelinesNum`、每个 pipeline 的 ranges、
  `perSetTexturesMaxNum`、`constantBufferMaxDataSize` 存档。

### D3　PSO：每 pipeline 一个，由对应的 ComputePass 引用

- `Factory::CreateShaderStageFunction(Compute)` + `SetByteCode(pipelines[i].computeShaderDXIL)` + `Finalize`。
- `PipelineStateDescriptorForDispatch` + 同一份 layout descriptor，每个 `pipelineIndex` 一个 PSO。
- NRD 系统按 `pipelineIndex` 缓存 PSO。外部 ComputePass 注册时调用 `ImportPipeline`，传入对应的 PSO 和创建该 PSO
  时使用的 layout。builder 将它们写入 `PassCompiledPSO` 和 `PassPipelineLayout`，每个 Scope 继承所属 Pass 的默认 PSO。
- 引擎每个 PSO 内部各建一个 `PipelineLayout`。切换 PSO 后，执行器按普通 Scope 路径绑定该 Scope 的表和 CBV。

### D4　bindings 与常量：按 Scope 声明，常量逐字段传入

- NRD 的 Build 按 `resources[]` 和当前 pipeline 的 ranges 声明 SRV/UAV 附件并绑定对应的数组槽位。
  图为每个 Scope 的本地 space 创建 `ShaderBindings`，由 `ScopeBinding` 持有到帧末。
  lowering 将声明的视图和常量填入这些对象，再通过 `ScopeState` 统一编译和使用。
- 初始化时在 NRD 接入层构建字段表。先确认实际 SDK 的 DXIL 能否提取常量反射，再复用
  `ShaderAssetCompiler` 的反射逻辑获取字段名、CB 寄存器和 space、字节偏移、大小及元素步长。
  若发行物缺反射，需从同一版本、同一编译配置取得字段元数据。并集 layout 按字段建立
  `ShaderInputConstantDescriptor`，合并前验证各 PSO 的字段偏移、尺寸和步长相容。
- Build 按当前 pipeline 的字段表从 `DispatchDesc::constantBufferData` 取值。先用
  `constantBufferDataSize` 检查每个字段的读范围，再逐项调用 `.Constant(name, bytes)`。
  `bytes` 是一个字段的字节 span。若字段在 HLSL CB 中有填充，接入层先按元素去掉填充，再交给现有字段
  写入逻辑恢复其 CB 步长。没有常量数据的 dispatch 省略这一步。
- `.Constant(name, bytes)` 是已实现的运行时单字段重载，沿用已有按名校验与拷贝语义。原有
  `.Constant(name, value)` 仍可直接传矩阵、向量和标量。Scope 在 Build 时复制每个字段，Compile 无需保留
  SDK 的指针。同一个寄存器内的字段最终仍组装成一份 GPU CB。
- 保留 `ScopeConstants` 的 8 条内嵌预留和单条 64 B 上限。REBLUR 4.18 的共享 CB 约有 81 个字段，
  单个 `float4x4` 占 64 B。实际字段超过 8 条时使用 `eastl::fixed_vector` 已有的堆扩展。
- SDK 的字段表和字节解析留在 NRD 接入层。自研或替换降噪器时，Scope、PSO 选择、SRV/UAV 声明、
  逐字段常量和图屏障都可以复用，替换 dispatch 生成和算法自己的历史管理即可。

### D5　权限边界

- Render 层的 `PassPipelineLayout.m_sharedSpaces` 记录哪些 space 由共享池提供。NRD 使用手工 layout，
  共享列表留空，两个 space 都由 Scope 持有，编号可以和引擎共享 space 重合。
- `CompileScopeBindings` 只向 `ScopeBinding` 持有的对象写值。Direct 共享资源从资源发布的
  `Shader*Usage` 独立填入共享池，Scope 只声明访问并沿用发布的视图。因此 RHI 无需保存共享归属。

### D6　图可见性、屏障、清屏

- 把终端输出、输入信号和 dispatch 间共享的池纹理都声明为图附件。按 `DispatchDesc.resources[]` 的实际读写声明 SRV/UAV，
  包括作为 scratch 的 `OUT_*` 和会写回的 `IN_MV`。图据此生成 Pass 依赖，并在 Scope 边界生成资源转换和 UAV 屏障。
- NRD 注入的 Clear dispatch 按 D1 的顺序执行。NRD 可能跳过 `denoisingRange` 外的像素，因此每帧需要在首个降噪
  dispatch 前将终端输出清零。使用图内清零操作，例如声明 UAV 写入的清零 ComputePass。

### D7　池与 ping-pong

- 按 `InstanceDesc::permanentPool/transientPool` 的 `TextureDesc{format, downsampleFactor}` 分配 RHI image，
  permanent 池由 view 持有并每帧导入，transient 池可由图分配。每个池槽位在同一帧内对应同一个资源，
  前后 Pass 通过该资源声明读写。
- 每帧按 `DispatchDesc.resources` 解析：`type` 是 `IN_*`/`OUT_*` 用引擎自己的视图表；
  `PERMANENT_POOL`/`TRANSIENT_POOL` 用 `pool[indexInPool]`。
- `indexInPool` 每帧会因 ping-pong 变化，**不能缓存**。

### D8　生命周期

- NRD 没有 resize：分辨率或 rect 变化 → 销毁重建 instance + 池，首帧用 `CLEAR_AND_RESTART`。
- history 复位：`ViewData::m_temporalHistoryValid`（相机切换/重置）→ `AccumulationMode::RESTART`；
  重建/首帧 → `CLEAR_AND_RESTART`，并执行注入的 Clear dispatch。
- `frameIndex` 严格 +1；pass 被跳过（未启用）时不要推进，也不要让 `m_CommonSettings` 的帧号与之一致性断裂。
- 多视图：instance 与池 per view；只有 MainView 跑 NRD。

### D9　信号层（只列改动点，细节见 `TODO_DirectLightingMISPlan.md`）

- hitT 归一化：`REBLUR_FrontEnd_GetNormHitDist`，参数与 CPU 的 `ReblurHitDistanceParameters` 同源。
  实时直接光的漫反射 `hitT` 取到最近遮挡物或可见光源样本的距离，见[方向光阴影与球体明暗过渡](#方向光阴影与球体明暗过渡)。
- normal/roughness：`NRD_FrontEnd_PackNormalAndRoughness`，编码与库编译宏一致；roughness 要 linear
  （引擎的 perceptual 与 alpha 是平方关系，用 `NRD_ROUGHNESS_ENCODING=SQRT_LINEAR` 最省事）。
- radiance：`REBLUR_FrontEnd_PackRadianceAndNormHitDist(..., sanitize)`；输出用
  `REBLUR_BackEnd_UnpackRadianceAndNormHitDist` 解包（`.w` 不是 radiance）。
- MV：天空/未写 velocity 的哨兵值改 0；2.5D（`.z = viewZprev - viewZ`）作为后续增强，GBuffer 的 velocity
  已有该通道。
- `denoisingRange` 作为 view 常量，同时用于夹 `settings.MaxDistance` 与 sky 的 viewZ。
- 合成：读解包后的 radiance，还原材质因子，pre-exposure 仍只做一次。

---

## 五、依赖与构建

NRD SDK 由 `cmake/NRD` 独立准备。该入口需要 CMake 3.30+、Git 和 VS x64。生成器应与 Spark 的构建环境一致。
例如在 VS 2026 环境下，从 Spark 仓库根目录运行

```powershell
cmake -S cmake/NRD -B build/nrd-sdk -G "Visual Studio 18 2026" -A x64
cmake --build build/nrd-sdk --target nrd-sdk
cmake --preset windows-msvc-debug
```

- 默认由 `nrd-sdk` target 检出 `v4.18.0`。已下载源码时，在 SDK 的配置命令里加 `-DSPARK_NRD_SOURCE_DIR=E:/NRD`，
  复用本地源码目录。NRD 的构建负责取得 ShaderMake、MathLib 和 DXC。SDK 使用静态库、内嵌 DXIL、
  `R10G10B10A2_UNORM` 法线编码和 `SQRT_LINEAR` 粗糙度编码。
- CMake 自动将 shader 编译产物写到 NRD 子构建目录的 `shaders/`。本地源码模式按源码路径隔离子构建缓存，使用时只指定
  源码目录和 SDK 准备工程的构建目录。
- 多配置生成器一次产出 `Lib/Debug` 和 `Lib/Release`，每套包含 `NRD.lib` 和 `ShaderMakeBlob.lib`。单配置生成器
  产出对应库。SDK 还包含 `Include` 和 `Shaders`，其中 `NRDConfig.hlsli` 由该次构建生成。
- Spark 默认启用 `SPARK_WITH_NRD`，使用 `build/nrd-sdk/_NRD_SDK`。SDK 在其他位置时，用 `SPARK_NRD_SDK_DIR` 指定。
  Render 层链接 `NRD::NRD`，Debug 用 Debug 库，Release、RelWithDebInfo 和 MinSizeRel 用 Release 库。
  缺失的 SDK 文件会在 CMake 配置时报出。无需 NRD 的构建可显式设置 `-DSPARK_WITH_NRD=OFF`。
- 信号打包接入时，将 SDK 的 `Shaders` 加进 Spark 的 DXC include 路径。将 `#include <NRD.h>` 收在 NRD 接入层。
- **一致性**：`NRD_NORMAL_ENCODING` / `NRD_ROUGHNESS_ENCODING` / 两个 space 号必须与引擎 shader 编译时用的
  `NRDConfig.hlsli` 是同一份；启动时用 `GetLibraryDesc()` 校验并断言，同时断言 `NRD_VERSION_MAJOR/MINOR`
  在已验证范围内（当前 4.18）。
- **许可证**：不把 SDK 源码/二进制提交进仓库（§4(e)：不能把 SDK 置于开源许可之下；若不提交，SparkEngine
  自身开源也可以只依赖用户提供）。分发使用 NRD 的**产物**时按 §6.1(c) 在致谢页署名并显示 NVIDIA Marks，
  Mark 使用需事前书面批准；拿不准按 LICENSE §19 的邮箱问一次。商用前确认（路线图第七节已列）。

---

## 六、阶段与验收

| 阶段 | 做什么 | 验收 |
|---|---|---|
| 1 | per-Scope bindings 与运行时逐字段常量（验收可延后） | 一个测试 Pass 的两个 Scope 分别绑定不同图、写不同目标；每个 Scope 按字段传入合计超过 64 B 的不同常量并验证结果；本地声明无法改写共享对象 |
| 2 | 外部 compute pipeline、并集 layout 与多个 Pass 的帧内编排 | 建出全部 NRD PSO；在 Build 中提交与 NRD grid 一致的 group 数；验证 `A → B → A` 中两个 A 共用 PSO、独立绑定且按序执行；跑一条 Clear dispatch，内容变 0 |
| 3 | NRD 系统 + 信号层最小改动 | REBLUR_DIFFUSE_SPECULAR 出图：静止画面收敛、无闪烁；关闭 NRD 时与现在逐像素一致（直通） |
| 4 | 合成 + 开关 | 编辑器可切降噪/直通；切换与 resize 不产生残留历史（画面无拖影） |
| 5 | 质量与参数 | 2.5D MV、validation 调试、antilag/预通道参数调优；相机运动下的拖影可接受 |

阶段 3 之前不要动合成 pass 的输入，保证"关掉 NRD 就是今天的效果"始终成立。

### NRDClear 集成验证

按第五节配置 SDK 后，从 Spark 仓库根目录构建并运行 DX12 验证程序。

```powershell
cmake --build --preset debug --target NRDClear
.\bin\Debug\NRDClear.exe
```

程序从 `REBLUR_DIFFUSE_SPECULAR` 的 `CLEAR_AND_RESTART` 列表选出写入 `OUT_DIFF_RADIANCE_HITDIST`
的 Clear dispatch，把普通 ComputePass 注册到 `RenderSystem` 的当前 PassContext。渲染系统随帧执行 SDK 的 DXIL、
常量和 group 数，示例读回结果后退出。成功时打印 `PASS` 并返回 `0`。
读回的 32×32 RGBA16F 纹理中，左上角 19×11 的 209 个像素应为四通道零，其余 815 个像素应保持四通道一。
像素不符时打印首个坐标和通道值，返回 `1`。

### 低帧率下的镜面高光拖影

默认管线的 REBLUR 合成已验证出图。低帧率相机移动时，地板上矩形面光源的高光会留下明显残影，
经过一段时间才恢复。高帧率时不明显，物体轮廓在同一场景中也没有明显残影。

| 试验 | 实测结果 | 当前状态 |
|---|---|---|
| 按平滑后的实际 FPS 换算 REBLUR 历史上限。主历史目标 0.5 秒，快速历史和稳定历史各 0.1 秒 | 残影依旧出现，恢复速度变快 | 已回退，恢复 SDK 默认设置 |
| 矩形灯采样主导高光且 GGX 跟踪其他事件时，尝试用镜面方向对同一盏灯的可见命中作为 `hitT` | 未观察到改善 | 已回退，恢复原 GGX 距离 |

缩短历史影响了残影的消退速度，残影首次出现在哪个 Pass 仍待确认。距离替换试验只覆盖通过条件的矩形灯像素，
抓帧时还需要确认复现区域的实际距离和镜面历史取样。接入 NRD 前，用户已验证原 TAA 画面没有这类拖影。
接入后 TAA 接收 REBLUR 合成后的 `SceneColor`，使用的运动纹理仍是 `ResolvedVelocity`。
NRD 使用单独的 `NRDMotion`，两者的颜色依赖和运动输入可分别检查。

下一轮用固定的相机路径和低帧率复现，记录残影刚出现和相机停止后的帧。

1. 同一帧对比 `DirectSpecularRadianceHitDistance` 的原始亮度、`NRDSpecularOutput` 的解包亮度、
   TAA 输入处的 `SceneColor` 和 TAA 输出 `TemporalAA`，记录旧高光最先出现在哪一份输出。
2. 如果残影从 REBLUR 开始，在残影和当前高光各取一个像素。比较 `NRDInputSpecular.a` 的归一化距离、
   `NRDReblurPrePass` 写出的 specular tracking distance，以及
   `NRDReblurTemporalAccumulation` 使用的表面重投影与虚拟反射重投影位置。记录是否取到了旧高光位置、
   以及该位置的历史是否被接受。

### 方向光阴影与球体明暗过渡

复现时场景只保留一盏零角尺寸的方向光。对照在同一帧合成，左半屏读取原始直接光，右半屏读取 REBLUR 输出。
两侧使用相同的材质还原与预曝光。关闭 TAA，固定相机，让地面投影和球体的明暗过渡都跨过视口中线。
REBLUR 使用 `79ad99bf` 的设置，主历史按 `0.10` 秒和实际帧率换算，全屏置信度为 `1`。

| 观察区域 | 原始直接光 | REBLUR 输出 |
|---|---|---|
| 地面的方向光投影 | 投影边界锐利 | 边缘出现灰色过渡带。使用遮挡物距离后轮廓更清楚，模糊仍可见 |
| 球体面向光源与背向光源之间的曲面 | 亮度平滑变暗 | 暗部出现明显的硬分界 |

RTXDI FullSample 先应用光源可见性，再将漫反射和高光送入降噪器。NRD-Sample 的太阳直射光则在合成阶段乘上
SIGMA 的可见性结果。对于当前硬阴影，REBLUR 的空间滤波会按 `hitT` 降低跨边界样本的权重，仍可能把亮度混入
阴影。分屏确认了两处异常都出现在使用 REBLUR 输出时，尚未定位到具体滤波 Pass。 [RTXDI 着色](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/ShadingHelpers.hlsli#L66-L102) · [NRD-Sample 太阳光合成](https://github.com/NVIDIA-RTX/NRD-Sample/blob/simplex/Shaders/Composition.cs.hlsl#L51-L67)

- `MakeSampledLightShadowRay` 复用修正起点与光源终点排除规则。实时光源采样使用最近不透明命中，从原始接收点到命中点计算 `DiffuseHitDistance`。光源可见时记录到采样点的距离，方向光继续使用远距离值。
- 同一条射线同时提供可见性和遮挡物距离。遮挡时该光源样本的 RGB 为 `0`，高光仍按已有的贡献信号选取发光体距离。`DirectLighting.hlsl` 将漫反射距离写入原始信号的 alpha，`NRDInput.hlsl` 再做归一化。
- `DirectLightingNRDComposite.hlsl` 中的 `kCompareRawAndDenoisedLighting` 默认是 `false`。改为 `true` 可复现左原始、右降噪的对照。

球面硬边的待验证假设是，`EvaluateDirectLightingLightSample` 在 BRDF 贡献为零时返回 `hitT = 0`，而相邻受光像素的方向光归一化距离可接近 `1`。这个跳变可能改变滤波半径和权重。下一步在同屏对照中一次只替换漫反射或高光其中一路，再查看产生硬边那一路的归一化 `hitT`。

### 移动软阴影的独立历史与阴影运动向量（待验证）

在当前 RELAX 管线的测试场景里，方向光和面光源同时存在时，整体光照趋于稳定，但移动遮挡物会在半影处留下拖影。用户确认 Confidence 能正确反映变化，之前调整 RELAX 置信度的读取坐标未观察到明显改善，delta 方向光对照基本没有拖影。漫反射预滤波半径保留为 `0`，以保护 delta 光源的硬阴影边缘。

待验证的假设是，接收面运动只能追踪同一块表面，而阴影的位移还取决于遮挡物与光源。地面保持静止时，移动遮挡物仍会让半影沿地面移动。用零表面运动重投影，会取到上一帧同一块地面上的旧阴影。阴影运动向量的目标是找到上一帧对应的阴影位置，保留能够重新对齐的历史。 [《Temporally Reliable Motion Vectors for Real-Time Ray Tracing》§4.1](https://sites.cs.ucsb.edu/~lingqi/publications/paper_trmv.pdf#page=4)

#### 重投影与信号边界

1. **保留已有阴影射线的几何信息。** 保存光源身份及灯面采样参数、接收点及几何法线。命中时还保存最近遮挡物的身份及其命中位置。现有查询已经返回实例索引、三角形索引、重心坐标和命中距离。跨帧对应仍需确认实例和三角形有效，并用上一帧的变换重建遮挡点。 [最近命中查询](../Engine/Asset/Shaders/Lib/RayTracing/RayTracing.hlsli#L7) · [当前直接光阴影射线](../Engine/Asset/Shaders/Lib/RayTracing/RayTracingDirectLighting.hlsli#L98)
2. **求上一帧的阴影落点。** 将灯面采样点、遮挡点和接收面的局部切平面移到上一帧。用灯面采样点与遮挡点的连线和接收面求交，再投影到上一帧屏幕。这个屏幕位置给出阴影历史的采样位置。对于有效的遮挡命中，可从已有射线结果推导这一步。 [论文 §4.1、式 (3)](https://sites.cs.ucsb.edu/~lingqi/publications/paper_trmv.pdf#page=4)
3. **在独立的阴影可见性历史里使用该位置。** 读历史时校验光源身份、接收面与遮挡关系。不同光源的阴影可以朝不同方向移动，所以合并后的漫反射和镜面光照仍使用表面运动，阴影的重投影应用于与光源关联的可见性信号。多灯场景的历史布局和开销要单独评估。面光源的着色贡献会随灯面采样点变化，后续合成时还要核对可见性与 BRDF、几何项的权重关系。
4. **处理缺少遮挡点和历史失配的区域。** 本帧射线未命中时，可以从同一光源、接收面相容的邻域传播有效阴影运动，再做空间重建。无法匹配的历史应回退到当前信号。宽半影内不同采样点可能对应不同遮挡物，局部非平面接收面也会增大求交误差，需要分别验证。 [论文 §4.1 的软阴影与邻域传播](https://sites.cs.ucsb.edu/~lingqi/publications/paper_trmv.pdf#page=4)

#### 等预算验收

复用现有移动遮挡物场景，固定相机、运动轨迹、阴影射线预算、历史长度和滤波参数。只切换阴影可见性的历史位置来源，比较**表面运动重投影**和**遮挡几何重投影**。记录运动中旧半影的残留、遮挡物停下后的半影噪声，以及额外的 GPU 耗时与历史资源开销。查看合成前的可见性和经过 TAA 后的最终画面，区分阴影历史与后续滤波的影响。

再用 delta 方向光检查硬边，用不同宽度的面光源半影、交叠的遮挡物和多个光源检查历史错配。根据这些结果决定是否将独立阴影历史接入现有直接光管线，并在 ReSTIR DI 接入后继续复用同一套运动场景做对照。

---

## 七、风险与未决

- **并集 layout 的可行性**：需要一个超集 root signature 被全部 pipeline 接受。开工第一件事是把
  `GetInstanceDesc()` 的全量信息打印出来存档，再定 D2 的数组长度与 CB 大小。
- **`descriptorPoolDesc.perSet*` 是启发式**（§2.4），不要直接当上限用。
- **Pass 顺序和资源版本**：阶段 2 验证当帧列表变动、重复 pipeline，以及同一纹理跨 Pass 从 UAV 写入切到 SRV 读取。
  同一 dispatch 对同一子资源既读又写时，单独验证其声明能否匹配 NRD 的 shader 访问方式。
- **编辑器视口的 rect/origin**：NRD 的 `inputRectOrigin/outputRectOrigin` 默认不支持
  （`NRD_SUPPORTS_VIEWPORT_OFFSET=0` 时必须为 0）。要么把 NRD 资源做成视口大小，要么打开这个编译开关。
- **性能**：每条 dispatch 一份 bindings 意味着每帧 N 次 descriptor 表更新 + N 次常量上传；REBLUR 是 7~10 条，
  预计可忽略，但要在阶段 4 量一次（尤其 + 切换 PSO 导致的重绑）。
- **常量布局**：REBLUR 4.18 的共享 CB 按源码计算约 896 B，字段总量大但每个矩阵只有 64 B。
  初始化时存档实际 SDK 的 `constantBufferMaxDataSize` 和字段偏移，确认共用 layout 的排列相容。
- **参数默认值**：第一版全部用 NRD 默认设置（`{}` 构造），不要先调参。

---

## 八、关联文档

- `TODO_RenderPipelineRoadmap.md` —— P6 与决策 4
- `TODO_DirectLightingMISPlan.md` —— 直接光的信号现状（距离语义、去调制）
- `TODO_RenderGraphItemPlan.md` —— pass/Scope 模型与"图在 pass 内部是瞎的"这条已接受的代价
- `TODO_TemporalHistoryValidationPlan.md` —— 跨帧历史与复位事件
- `TODO_BindingModelPlan.md` / `TODO_AttachmentBindingPlan.md` —— space 分层与绑定模型

外部资料（版本 4.18）：

- `NRD/Include/NRDDescs.h`、`NRDSettings.h` —— 资源枚举、`CommonSettings`、各降噪器设置
- `NRD/Source/InstanceImpl.cpp` —— dispatch 列表如何生成、池、ping-pong、Clear 注入
- `NRD/Source/Reblur.cpp`、`Source/Denoisers/Reblur_DiffuseSpecular.hpp` —— REBLUR 的链与每 pass 的读写
- `NRD/Source/Relax.cpp` —— A-trous 的 binding variant 与重复 dispatch
- `NRD/Shaders/*.resources.hlsli` —— 每个 pass 的常量结构、sampler、寄存器列表
- [`NRD/Shaders/REBLUR_Config.hlsli`](https://raw.githubusercontent.com/NVIDIA-RTX/NRD/v4.18.0/Shaders/REBLUR_Config.hlsli#L107) —— REBLUR 共享常量字段
- `NRD/LICENSE.txt` —— 修改授权（§1(b)/§4(b)）、开源限制（§4(e)）、致谢（§6.1(c)）
