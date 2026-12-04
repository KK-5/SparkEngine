# NRD 直射光双向样本置信度接入方案

Spark 当前给 RELAX 的 diffuse 和 specular 绑定同一张值为 `1` 的置信度纹理。接入按像素变化的置信度，让灯光开启、关闭、移动或遮挡变化时，RELAX 能在受影响的区域更快降低旧光照的权重。

方案沿用 RTXDI 的双向样本复测思路。对齐两帧中同一个接收表面，在小块内从两帧已缓存的样本中选一个贡献较强的样本，再到另一帧评估同一个光源采样点。每个有效探针只做一次跨帧评估。 [RTXDI 置信度方案](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Doc/Confidence.md#temporal-gradients-in-rtxdi)

## 1. 两帧光追场景

### 实现进展（2026-11-26）

- `RayTracingSceneSystem` 在一块 512 MiB 的 AS buffer 中预留两个独立的 TLAS 区间，其余空间继续分配给 BLAS。每帧在 Graphics 队列构建一次当前 TLAS，上一帧的结果留在原区间。实例输入和 scratch 各复用一份，构建与查询沿用 RenderGraph 的资源依赖和整块 buffer 屏障。 [场景系统](../Engine/Code/RunTime/Feature/Render/RayTracing/RayTracingSceneSystem.cpp) · [原光追场景方案](TODO_RayTracingScenePlan.md)
- `RayTracingSceneTag` 发布当前帧的 `g_RayTracingScene`，现有 pass 继续通过 `ImportShared` 读取。`GetCurrentTopLevel()` 和 `GetPreviousTopLevel()` 分别提供两帧的 AS 对象和区间。首帧或紧邻上一帧未安排 TLAS 构建时，`GetPreviousTopLevel()` 返回空。置信度 pass 普通导入 AS buffer 一次，在同一个 scope 声明两次 `ReadAccelerationStructure`，分别显式绑定对应的 AS 和区间。 [场景接口](../Engine/Code/RunTime/Feature/Render/RayTracing/RayTracingScene.h)
- 两帧可共享静态 BLAS。网格删除或替换时，旧 BLAS 对象和存储区间沿用设备延迟回收，覆盖上一帧 TLAS 在本帧的读取。后续接入顶点形变时，需要用构建输入版本识别变化，并为仍被历史引用的 BLAS 保留旧地址。 [BLAS 生命周期](../Engine/Code/RunTime/Feature/Render/RayTracing/RayTracingBottomLevel.cpp)

第一步代码已实现，编译和 GPU 验证待完成。

## 2. 灯光持久化和跨帧身份

### 场景灯光已实现（2026-11-26）

- 方向光、点光、聚光和矩形灯的实体通过 `LightSlot` 持有稳定槽位。设备端 `g_Lights` 是持久的 `DeviceArray`，每槽的 `LightRecord` 保存当前与上一帧的 `LightData`。`GetLightBySlot(slot, previousFrame)` 按同一个槽号读取两帧。GPU 类型值 `0` 表示 `Invalid`，有效灯光类型从 `1` 开始。 [灯光组件](../Engine/Code/RunTime/Feature/Render/Binding/Scene/SceneBinding.h) · [GPU 记录](../Engine/Asset/Shaders/LightData.hlsli) · [读取接口](../Engine/Asset/Shaders/SceneBindings.hlsli)
- 新灯的上一帧记录从 `Invalid` 开始。删灯当帧，`RemovedLightSlot` 暂存槽号和最后一份参数，灯光更新将该槽的当前记录写为 `Invalid`，上一帧保留最后一份有效参数。移除 `LightSlot` 后，槽位从当帧进入延迟回收，临时组件在同一次更新结束时清理。相邻两帧的样本可以直接记录槽号，回收延迟覆盖这一引用窗口。 [槽位更新](../Engine/Code/RunTime/Feature/Render/Binding/Scene/SceneBindingSystem.cpp)
- `g_LightSlotCount` 是当前最高活动槽号加一，无活动灯时为零。权重树的场景灯叶子直接对应槽号，空槽权重为零，自发光实例叶子排在场景灯槽区间之后。矩形灯求交直接扫描场景灯槽，只处理矩形灯。 [权重树](../Engine/Asset/Shaders/Lighting/LightWeightTree.hlsl) · [矩形灯求交](../Engine/Asset/Shaders/Lib/Sample/LightIntersection.hlsli)
- `DeviceArray::GetInitializationRanges()` 提供本次需要初始化的合并字节区间。`SceneLightPageClear` 在 Graphics 队列用 RenderGraph 的 `FillBuffer` 清零这些区间，随后 `SceneLightUpdate` 用 `ElementUpdate.hlsl` 写入变更记录。清零和更新通过同一个 buffer 的写入依赖排序。 [区间接口](../Engine/Code/RunTime/Feature/Render/Binding/DeviceArray.h) · [灯光更新 pass](../Engine/Code/RunTime/Feature/Render/Binding/Scene/SceneBindingSystem.cpp) · [FillBuffer](../Engine/Code/RunTime/Feature/Render/RenderGraph/PassScopes.h)

### 自发光网格与解析灯共用光源表（设计）

`g_Lights` 的同一个分配器为解析灯和自发光网格实例分配稳定槽位。每个槽继续使用 `LightRecord { current, previous }`，每帧的 `LightData` 独立保存类型。新增 `EmissiveMesh` 类型后，网格源所需的变换、几何快照、版本和发光纹理引用都放在当帧的 `LightData` 中。 [现有光源记录](../Engine/Asset/Shaders/LightData.hlsli) · [灯光槽位](../Engine/Code/RunTime/Feature/Render/Binding/Scene/SceneBinding.h)

#### GPU 布局

`LightData` 使用带类型标签的固定布局，公共字段直接访问，其余字段按 `type` 解码。下表中的分量顺序为 `x`、`y`、`z`、`w`。

| 字段 | 字节偏移 | 解析灯 | 自发光网格 |
| --- | ---: | --- | --- |
| `float3 color`、`uint type` | 0、12 | 光色、类型 | 发光颜色、`EmissiveMesh` |
| `uint4 payload[0]` | 16 | `direction.xyz`、`directionalConeHeight` | 物体到世界仿射变换的第 0 行 |
| `uint4 payload[1]` | 32 | `position.xyz`、`invRange` | 变换的第 1 行 |
| `uint4 payload[2]` | 48 | `cosInner`、`cosOuter`、`shadowIndex`、`shadowMapCount` | 变换的第 2 行 |
| `uint4 payload[3]` | 64 | `right.xyz`、`shadowMaskIndex` | `firstIndex`、`vertexOffset`、`indexByteStride`、`triangleCount` |
| `uint3 extra` | 80 | `halfWidth`、`halfHeight`、`castShadow` | 几何版本、发光纹理索引、`localSurfaceArea` |
| `float intensity` | 92 | 光强 | 发光强度 |

C++ 按固定偏移打包，初始化所有上传字节，并用 `sizeof` 和 `offsetof` 校验布局。HLSL 通过 `DecodeAnalyticLight()` 和 `DecodeEmissiveLight()` 提供具名字段，在解码时用 `asfloat()` 和 `asint()` 解释对应位模式。采样和求交代码使用解码后的字段。网格光源沿用当前总是投射阴影的策略，法线变换从模型变换推导。 [当前采样策略](../Engine/Asset/Shaders/Lib/Sample/LightSampling.hlsli) · [几何读取](../Engine/Asset/Shaders/Lib/Geometry/MeshGeometry.hlsli) · [网格权重](../Engine/Asset/Shaders/Lighting/LightWeightTree.hlsl)

用仓库自带的 DXC 编译了上述固定布局。DXIL 和 Vulkan SPIR-V 的 `LightData` 都为 96 B，`LightRecord` 步长都为 192 B。这个验证只覆盖布局，接入后的 shader 和渲染仍待验证。

#### 槽位更新、采样与复测

- 材质和几何准备好后，`InstanceBindingSystem` 识别可采样的发光实例，`SceneBindingSystem` 为它分配或沿用光源槽。实例上传前，用 `InstanceData` 的一个 padding 字段存本帧 `LightSlotId`，以 `UINT32_MAX` 表示实例没有光源槽。GGX 命中后用 `InstanceID` 读取该槽号，再按槽查权重树叶子。 [发光实例判定](../Engine/Code/RunTime/Feature/Render/Binding/Instance/InstanceBindingSystem.cpp) · [实例数据](../Engine/Code/RunTime/Feature/Render/Binding/Instance/InstanceData.h) · [GGX 命中后的光源 PDF](../Engine/Asset/Shaders/Lib/RayTracing/RayTracingLighting.hlsli)
- 活动槽先执行 `previous = current`，再写本帧状态。新光源的 `previous.type` 为 `Invalid`。关灯或删除当帧将 `current.type` 写为 `Invalid`，`previous` 保留上一帧的有效值。槽位和历史引用的几何分配、纹理及描述符留到相邻帧的 GPU 读取完成后再回收。历史样本只用于相邻的有效帧，查找时允许访问刚删除且已经超出本帧 `g_LightSlotCount` 的槽。 [槽位更新](../Engine/Code/RunTime/Feature/Render/Binding/Scene/SceneBindingSystem.cpp) · [历史读取接口](../Engine/Asset/Shaders/SceneBindings.hlsli)
- 权重树按 `g_Lights` 槽号建叶子，只用 `current` 估算权重，`Invalid` 槽权重为零。迁移完成后移除 `g_EmissiveInstanceIDs`。第一版的矩形灯求交继续遍历当前槽范围并筛选矩形灯。 [权重树](../Engine/Asset/Shaders/Lighting/LightWeightTree.hlsl) · [矩形灯求交](../Engine/Asset/Shaders/Lib/Sample/LightIntersection.hlsli)
- 网格样本保存光源槽号、三角形索引和重心坐标。复测从目标帧的 `LightData` 取几何快照和变换，重建采样点和 UV，再用该帧的发光颜色、强度和纹理求值。两帧可共享静态顶点、索引和发光纹理。第一版在发光纹理版本变化、几何拓扑无法对应或历史资源不可读时跳过该探针。确认目标帧光源已关闭或删除时，目标帧贡献按零处理。 [当前网格采样](../Engine/Asset/Shaders/Lib/Sample/LightSampling.hlsli) · [发光求值](../Engine/Asset/Shaders/Material/MaterialTemplate.hlsli) · [材质贴图生命周期](../Engine/Code/RunTime/Feature/Render/Material/MaterialTextureSystem.cpp)

## 3. 表面配对和光源样本历史

本步的交付是可跨帧读取的光源样本和通过验证的表面配对。光源样本记录已接入 `DirectLighting.hlsl`（`SampleIdentity`、`SampleData`）；表面配对和历史读取仍为评审基准。公共几何验证已迁出，见下面「实现进展」。

### 光源样本记录

在直射光 pass 的光源采样分支中记录样本，并在合并 GGX 前取得该分支自己的 diffuse 和 specular 贡献。现有 `LightSampleLocation` 已经携带重建光源采样点所需的数据。 [双样本直射光方案](TODO_DirectLightingMISPlan.md) · [采样数据](../Engine/Asset/Shaders/Lib/Sample/LightSampling.hlsli#L15-L22) · [直射光估计器](../Engine/Asset/Shaders/Lib/RayTracing/RayTracingDirectLighting.hlsli#L61-L122)

| 数据 | 记录约定 |
| --- | --- |
| 光源身份 | `g_Lights` 的稳定槽号。槽 `0` 有效，可用 `INVALID_LIGHT_SLOT` 表示没有样本。 |
| 采样位置 | 矩形灯和有角半径的方向光保存二维灯面采样坐标，点光和聚光用槽号定位。发光网格保存三角形索引和两个重心分量。 |
| 样本贡献 | 分别记录该光源样本的 diffuse 和 specular 贡献。两路线性亮度是供选样和梯度计算使用的候选格式，精度随第 4 步的贡献定义一起验证。 |

采样成功后先保留样本身份，再做接收面、BRDF 和可见性判断。有效样本被挡时保留位置，贡献写零。样本记录复用直射光已有的查询结果。现有估计器的两路贡献都除以光源选择 PMF 与灯内采样 PDF 的乘积，specular 还乘以 MIS 权重。缓存贡献的定义要和第 4 步的复测公式一起确定。 [光源分支的提前退出和贡献计算](../Engine/Asset/Shaders/Lib/RayTracing/RayTracingDirectLighting.hlsli#L65-L122)

### 公共时域几何验证

把重投影和历史深度判断放到公共阶段，供 TAA、光照复测和后续时域累积复用。公共结果要能定位**实际验证过的历史位置**，同时给出几何有效性。消费者在同一个视图和坐标约定下使用这份结果。 [重投影工具](../Engine/Asset/Shaders/Lib/Temporal/TemporalReprojection.hlsli) · [时域历史验证](TODO_TemporalHistoryValidationPlan.md)

- 公共阶段读取 `ResolvedVelocity`、当前 `SceneDepth` 和视图数据，并通过 `ReadPreviousImage` 声明历史 `SceneDepth`。检查深度历史的 `BindValid`、运动有效位、坐标边界和 `temporalHistoryValid`。用各当前深度样本自己的 `currentViewZ + ResolvedVelocity.z` 预测上一帧线性深度，再用上一帧投影参数解码历史深度。公共阶段随消费者启用，光照复测在关闭 TAA 时也能使用。 [历史图像读取示例](../Engine/Code/RunTime/Feature/Render/Feature/TemporalAA/TemporalAAPass.cpp#L99-L107)
- 以现有 TAA 行为作为迁移基准。沿用邻域运动代表像素的选择、当前和历史各自的 `2×2` 深度范围，以及天空深度处理。几何结果提供 TAA 实际采用的上一帧无 jitter 历史 UV、几何通过状态和颜色裁剪所需的 `edgeStrength`，并保留运动代表像素的信息。用上一帧 jitter 从历史 UV 推导上一帧光栅位置。具体输出布局结合显存和带宽确定。 [公共深度包络](../Engine/Asset/Shaders/Lib/Temporal/TemporalHistoryValidation.hlsli#L139-L224) · [公共运动选择和历史 UV](../Engine/Asset/Shaders/Lib/Temporal/TemporalHistoryValidation.hlsli#L92-L137)
- TAA 接入公共结果后，直接消费已验证的历史 UV 和 `edgeStrength`，省掉内部的重复深度判断。颜色历史的资源有效位、重置、运动权重、颜色裁剪和混合仍由 TAA 处理。完成几何验证后，可用有有效观测的光照置信度进一步降低灯光变化区域的历史权重。 [TAA 历史读取和混合](../Engine/Asset/Shaders/TemporalAA/TemporalAA.hlsl#L199-L221)

#### 实现进展（2026-11-30）

- 公共阶段落在 `Lib/Temporal/TemporalHistoryValidation.hlsli`：不声明寄存器、不做过滤，深度、运动和坐标由调用方的纹理参数传入。足迹运动选择、当前/历史 `2×2` 深度包络、`edgeStrength` 与统一入口均已迁出，`TemporalAA.hlsl` 不再保留副本；`TemporalReprojection.hlsli` 只补 `TemporalViewPixelBounds`，仍是纯坐标工具。 [公共几何验证](../Engine/Asset/Shaders/Lib/Temporal/TemporalHistoryValidation.hlsli) · [TAA 消费者](../Engine/Asset/Shaders/TemporalAA/TemporalAA.hlsl#L157-L221)
- `SelectTemporalMotion(..., radius)` 决定运动来自谁：`1` 是 TAA 的 3×3 最长运动基准，`0` 只用中心像素自身的运动。逐表面消费者必须用 `0`，否则轮廓处会与邻面配对；下文「接收点本身的对应关系」由这个参数直接满足，不需要额外判断。
- `ValidateTemporalHistory` 依次检查调用方的资源有效位（`HistoryResourcesValid`，即各 pass 的 `BindValid` 与显式 reset）、`view.temporalHistoryValid`、中心运动有效、运动拒绝和 UV 边界，通过后才执行深度包络。输出 `HistoryViewUV`（上一帧无 jitter，颜色和光照历史的重投影坐标）、`PreviousRasterViewUV`（再加该帧 jitter，上一帧深度与逐像素记录的采样位置）、`EdgeStrength`、`MotionConfidence` 和运动代表像素。
- 运动拒绝改为可选：`MotionRejectionPixels` 为 `0` 时 `MotionConfidence` 恒为 1，TAA 仍传 `128`。这是迁移中唯一有意的语义差异，旧值 `0` 会除零并按拒绝全部历史处理。光照复测不应因运动长度拒绝配对，但深度包络与 UV 边界照常生效。
- 没有改动资源、绑定、常量和 C++，TAA 的 pass 与反射配置不变；没有新增全屏纹理或 pass。把结果物化的前提仍是多个消费者需要完全相同的逐像素坐标和判定，见 [时域历史验证方案 §2](TODO_TemporalHistoryValidationPlan.md)。
- 验证：`ps_6_6`、`vs_6_6`、`cs_6_6`（含一个只用 `radius 0` 的最小计算着色器消费者，验证后续复测 pass 的调用形式）和 `-spirv` 均用仓库自带 DXC 编译通过。`-Od` 下迁移前后 `textureLoad` 40/40、`sampleLevel` 6/6、`dot2`/`dot3`、`rawBufferLoad`、`cbufferLoadLegacy`、`unary` 完全一致；优化后静态指令数的差异来自基线那两个 `[unroll]` 循环被 LLVM 重新卷绕，动态负载相同。
- 仍待用户验证：TAA 画面与迁移前的实际历史 UV、几何接受结果、`edgeStrength` 对比，以及首帧、关闭 TAA、尺寸变化、静态场景、物体轮廓和相机/物体运动用例；GPU 时间也要在同一段场景中复测。

### 光源样本配对和历史读取

- 光照复测以公共几何验证通过为前提，再检查被选接收点和保存的旧探针是否对应。邻域选出的运动代表像素可能与接收点分属不同表面，轮廓处需要检查接收点本身的对应关系。若历史只保留稀疏探针，记录其实际光栅位置，并检查它与重投影落点的距离及深度一致性。
- 光照历史读端独立声明样本图的 `ReadPreviousImage`，检查样本图的 `BindValid` 和样本有效性。首帧、视图重置、尺寸变化或历史缺失时，本帧仍可生成新记录。没有匹配的旧探针时，该位置缺少有效光照观测，公共几何结果仍可供 TAA 使用。

### 选样密度与显存预算

RTXDI 的选样基准是先完成着色，再在每块内比较两帧已配对候选的亮度。Spark 的历史密度和 GPU 布局仍待确定。每块保留一条记录可作为低显存候选，需测量亮点和窄阴影覆盖率、运动时的配对成功率，以及压缩记录所需的临时显存和带宽。光照前预选像素会限制着色后可比较的候选范围，需单独验证这一取舍。 [RTXDI 的块内选样](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/DenoisingPasses/ComputeGradients.hlsl#L32-L79)

按 Spark 当前纹理格式计算，4K 下保留一帧全分辨率着色法线、材质和底色约需 95 MiB，加上几何法线和阴影起点偏移合计约 190 MiB，深度另计。这是原始格式估算。旧着色属性的保存方式需结合探针密度和 GPU capture 决定。 [Spark GBuffer 格式](../Engine/Code/RunTime/Feature/Render/Feature/GBuffer/GBufferPass.cpp#L49-L55)

#### 已定（2026-11-30）

- **探针密度按块，默认 `2×2`**（像素数的 1/4；4K 约 2.07M 探针）。档位只开放 `1×1` / `2×2` / `4×4`，作为 `DenoisingSettings` 的枚举热改（编辑器面板已可实时修改），不提供任意分辨率缩放：块语义、记录布局和 A/B 对比都需要离散档位。`1×1` 只作为对照，不作为默认。
- **块内全扫描**：每块读自己的全部记录，取两帧中较强的一条做一次跨帧评估。这样记录读取总量与全分辨率相同（全扫描 N² 条 × P/N² 块 = P 条），只有射线数按块面积下降；反过来只读块内一个固定像素能省带宽，但会漏掉块内唯一的亮点，与"亮点和窄阴影覆盖率"的验收项冲突。
- **记录沿用步骤 3 的全分辨率布局**，本步只增加上一帧拷贝（`ReadPreviousImage`）：`SampleIdentity` 8 B + `SampleData` 16 B，4K 约 200 MiB。按块压缩记录（每块一条，显存降到 1/4）留作后续；它要求块内选样从扫描改成预选，需要单独测量。
- **置信度输出保持全分辨率单通道**：RELAX 按 denoiser 分辨率读 `IN_DIFF_CONFIDENCE` / `IN_SPEC_CONFIDENCE`，当前 RELAX 是全分辨率。探针按块计算、结果写满块内所有像素，不新增上采样 pass。现在 NRD 侧两个输入映射到同一张 1×1 `R32_FLOAT`，接入时拆成 diffuse / specular 两张。
- **NRD 的取样坐标**：`RELAX_TemporalAccumulation.cs.hlsl` 用 `prevUVSMB` 读置信度，`RELAX_Atrous.cs.hlsl` 用当前 `pixelUv` 读且源码自带 TODO，同一个纹理被两种坐标采样。第一版按当前帧坐标输出，靠空间滤波吸收这个偏移；若"相机运动 + 灯光变化"这组的拖尾仍明显，再改为按 `prevUV` 散射（`InterlockedMin/Max` 打到 `R32_UINT`）。
- **不依赖 TAA**：探针 pass 自己声明 `ReadPreviousImage("SceneDepth")`，图按名字共享上一帧拷贝并提供独立的 `BindValid`，关闭 TAA 时同样工作。
- **成本量级**：4K 下 2.07M 次复测 = 每次 1 条阴影射线，约为直射光 pass 现有射线数（每像素灯采样 + GGX 共 2 条）的 12.5%；梯度缓冲按半分辨率 `RG32F` 存放 diffuse/specular 梯度，约 17 MiB。
- **调试通道**：编辑器 View 下拉新增 `Confidence`（`ViewportRenderMode::Confidence`）。红为 diffuse 置信度下降，绿为 specular 下降，黑为两者都可信；按 OETF 编码，小幅下降也看得见。没有 denoiser 的帧退回 Lit，因为置信度只作为 denoiser 输入存在。抓帧看不到变化，所以这个通道只能实时观察。

  另加 `Gradient`：三个通道都是**比值**，所以不需要曝光标定——红 = `Δspec/refSpec`（specular 瓣自己的相对变化）、绿 = `refSpec/total`（specular 在探针里占多少，用于判断该瓣的参考值是否退化）、蓝 = `Δdiff/refDiff`（diffuse 瓣自己的相对变化）。置信度通道经 `pow(·, sensitivity)` 压缩后，"有点差异"和"差异等于参考"看起来一样，这个通道能分开。

  注意 `Confidence` 显示的是当前帧置信度，不是 RELAX 时域累积读的那张（散射后的 `NRDPreviousConfidence*`）。
- 置信度按信号拆成两张全分辨率 `R8_UNORM`，再按 RELAX 的采样坐标分一套：`NRDHistoryConfidence*` 是当前帧坐标，给空间趟和视口通道；`NRDPreviousConfidence*` 是 distrust 散射到 `prevUVSMB` 之后的结果，只给时域累积。`NRDSystem` 按 `RelaxStage` 选纹理。

第 3 步验收检查现有直射光输出是否一致，并在 GPU capture 中核对光源槽号、采样坐标、零贡献样本和配对位置。TAA 迁移前后对比实际历史 UV、几何接受结果和 `edgeStrength`。覆盖首帧、关闭 TAA、尺寸变化、静态场景、物体轮廓及相机和物体运动。

## 4. 双向复测和时域梯度

在直射光之后生成低分辨率梯度。对通过表面验证的候选，比较两帧缓存的贡献，选择较强的一侧。以 RTXDI 为验证基准，沿用**被选中样本来源帧**的着色属性，在另一帧重建接收点的世界位置，再用目标帧的灯光与 TLAS 做一次跨帧评估。用复测结果与来源帧缓存的贡献求差。目标帧确实没有该光源时，目标帧贡献按零处理。 [RTXDI 表面重建与复测](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/DenoisingPasses/ComputeGradients.hlsl#L101-L149)

缓存与复测使用一致的贡献定义，避免光源选择概率或 MIS 权重的变化形成虚假的光照梯度。保留面积光随距离和灯面朝向变化的几何换算。分别记录 diffuse 和 specular 的贡献差与参考亮度，供后续滤波。 [采样 PDF 的几何换算](../Engine/Asset/Shaders/Lib/Sample/LightSampling.hlsli#L102-L125) · [RTXDI 梯度计算](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/DenoisingPasses/ComputeGradients.hlsl#L128-L142)

着色历史的格式随复测支持的着色模型确定。当前 `DefaultLit` 的字段只能描述现有 BRDF，自定义材质可能需要切线、额外粗糙度或其他输入。两边统一用本帧材质并复用旧可见性属于待验证的备选。Spark 的光源分支可能在 BRDF 为零时提前返回，届时历史可见性未知，零贡献无法提供复测所需的可见性。 [当前材质输入](../Engine/Asset/Shaders/Lighting/DirectLighting.hlsl#L77-L86) · [可见性查询前的退出条件](../Engine/Asset/Shaders/Lib/RayTracing/RayTracingDirectLighting.hlsli#L68-L96)

发光网格换几何范围或发光纹理会换槽，旧槽目前与删灯一样写成 `Invalid`。落实第 2 步的复测约定时，需要区分资源替换和真关灯，并验证旧几何与纹理的可读性。 [发光网格换槽](../Engine/Code/RunTime/Feature/Render/Binding/Scene/SceneBindingSystem.cpp#L350-L375) · [旧槽更新](../Engine/Code/RunTime/Feature/Render/Binding/Scene/SceneBindingSystem.cpp#L467-L478)

### 实现进展（2026-12-01）

- `LightHistoryGradientPass` 在直射光之后、NRD 之前，按 2×2 块出半分辨率 `RGBA32F`：`xy` 为 diffuse / specular 的贡献差，`zw` 为对应的较亮参考值，零参考表示该块没有观测。探针密度是 2×2，和 RTXDI 的 3×3 stratum 不同，按当前决定先保持。 [梯度 pass](../Engine/Code/RunTime/Feature/Render/Feature/Lighting/LightHistoryGradientPass.cpp) · [梯度着色器](../Engine/Asset/Shaders/Lighting/LightHistoryGradient.hlsl)
- **每块一个 (像素, 帧) 对**：按缓存亮度的 `max(两瓣)` 在块内扫描，当前侧要同时赢过"块内最好"和"本像素的上一帧"，所以平局倾向上一帧；选中后只做一次重建和**一条射线**，射线打在目标帧的 TLAS 上——来源是当前帧就用上一帧的，反之用当前的，两个 TLAS 同一次导入、各绑一个区间。差值与较亮参考按信号分别记录。选区度规和平局规则与 RTXDI 一致。
- 双向取代了原来的补充手段：`IncludeRemovedLight`、`max(|cached|, |cached − unoccluded|)` 的上界筛选，以及按 lobe 分别取块内最大值的累积都删掉了——灯被移除时上一帧那侧亮度更高，会被选为来源帧，在目标帧重算得到零，梯度自然等于满额。副作用是块内扫描不再对每个候选做重建，重建和 BRDF 只在胜者上做一次。
- **接收点重建与视线**。当前世界点投到上一帧，若与运动矢量的量化预测一致，直接复用世界点。否则用预测的上一帧 UV 和深度经 `prevInvViewProj` 反投影。旧样本胜出时，把这段世界位移施加到旧样本自己的光栅落点。BRDF 的 `V` 从来源帧的相机和原始采样点求出。`ViewData` 补了 `prevInvView`，GPU 记录现在为 800 B。 [接收点与视线重建](../Engine/Asset/Shaders/Lighting/LightHistoryGradient.hlsl#L128-L153) · [视图数据上传](../Engine/Code/RunTime/Feature/Render/Binding/View/ViewBindingSystem.cpp#L93-L95)
- **着色材质来自样本来源帧**。梯度 pass 对 `GBufferNormal` / `GBufferSurface` / `GBufferBaseColor` 声明 `ReadPreviousImage`，旧样本胜出时在旧像素解码。几何法线和阴影起点偏移仍取本帧，用于背面判断和构造射线。渲染图通过保留 backing 提供历史图，4K 下上一帧三张图的原始大小约 95 MiB。
- 只做解析灯：发光网格样本整块跳过（需要几何与发光纹理快照，依赖第 2 步的复测约定）；与上一帧材质同样跳过非 `DefaultLit` 的着色模型。

### 与 RTXDI 的差异（梯度侧）

| 编号 | RTXDI | 当前 | 状态 |
| --- | --- | --- | --- |
| G1 选区 | 块内按 `max(两瓣亮度)` 选**一个**探针，平局倾向上一帧 | 同左：扫描只读记录，胜者才重建 | **已实现** |
| G2 方向 | 来源帧可以是当前或上一帧，目标帧用对应的灯光与 TLAS，仍是每块一条射线 | 同左：两个 TLAS 各绑一个区间，按来源帧选择 | **已实现** |
| G3 着色材质 | 用来源帧的 G-buffer 材质和视线，按世界位移重建复测位置 | 保留法线、材质和底色三张历史图，从来源帧恢复 `V`，按接收面世界位移搬运旧样本 | **已实现**。几何法线和阴影起点偏移仍取本帧 |
| G4 类型变化 | 光源索引映射成功即重测，点光换聚光也能测到 | 用目标帧的灯光类型直接重算，不再按类型跳过 | **已实现**（随 G1/G2） |
| G5 发光网格 | 多态光源覆盖 | 跳过（需要几何与发光纹理快照，依赖第 2 步的复测约定） | 随第 2 步一起做 |

块内亮度全为零说明两侧都不可见，确实没有变化可报；射线仍是每块一条，只是会打在两个 TLAS 之一上。

## 5. 置信度滤波和 RELAX 输入

将梯度与参考亮度的比值映射到 `[0, 1]`，生成独立的 diffuse 和 specular 置信度。RELAX 的时域累积按上一帧的 UV 取置信度。首帧、视图切换、尺寸变化或历史资源缺失时，沿用 RELAX 的重启或中性置信度路径。空间滤波的恢复条件见第 6 节。 [RTXDI 置信度转换](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Doc/Confidence.md#converting-the-gradients-into-confidence) · [NRD 输入契约](https://github.com/NVIDIA-RTX/NRD/blob/v4.18.0/Include/NRDDescs.h#L46-L55)

### 实现进展（2026-12-01）

三段：`NRDInputPass`（pack）→ `NRDConfidenceScatter` → `NRDConfidenceResolve`。 [输入打包](../Engine/Asset/Shaders/Lighting/NRDInput.hlsl) · [散射](../Engine/Asset/Shaders/Lighting/NRDConfidenceScatter.hlsl) · [解析](../Engine/Asset/Shaders/Lighting/NRDConfidenceResolve.hlsl)

- **à-trous 空间滤波暂时关闭**。四趟 Pass 和 ping-pong 临时纹理已从渲染图移除，`Gradient` 视图和 NRD 直接读取原始 `2×2` 探针。滤波 shader 源码保留。 [梯度图声明](../Engine/Code/RunTime/Feature/Render/Feature/Lighting/LightHistoryGradientPass.cpp#L54-L60) · [滤波 shader](../Engine/Asset/Shaders/Lighting/LightHistoryGradientFilter.hlsl)
- **pack**。双线性升采样探针梯度，经过 `max(g, 0)`、参考亮度偏置、`saturate(1 − Δ/ref)` 和 `pow(·, sensitivity)` 映射为置信度。随后按运动重投影上一帧置信度，在 `pow(x, 0.25)` 空间按 `blendFactor` 混合。天空、视口外和非 `DefaultLit` 得到中性值 1。各像素都会清零散射用的打包缓冲。
- **弱瓣下限（有意偏离参考实现）**：分母取 `max(ref_lobe, 0.25 × total) + darknessBias`。RTXDI 的 `darknessBias` 是绝对亮度，只覆盖"整个探针都暗"；而探针按亮度选出后，另一瓣常常只占总量百分之几（哑光表面远离高光方向时 specular 就是如此），它的"相对变化"是小量除以小量，任何舍入级差异都会得出 1，整条通道恒为 distrust。`max` 保证主瓣（占总量 25% 以上）的分母原封不动，所以主导通道仍与参考实现一致；0.25 是"一个瓣要变化到像素总光的这个比例才够格完全重置历史"。
- **scatter**：把 distrust 量化到两个 8 位通道，用原子最大散射到 RELAX 双线性会读到的 4 个 texel。坐标严格按 `prevUVSMB = pixelUv + mv`（`RELAX_TemporalAccumulation.cs.hlsl`），所以 RELAX 在时域累积里读到的是**当前像素**的置信度，而不是"上一帧那个位置的表面"的置信度。多对一时取最强 distrust，偏保守。
- **resolve**：解包成两张 R8，只给时域累积阶段；空间趟和视口通道仍读 pack 出来的当前帧置信度。所以 `Confidence` 通道显示的不是时域累积实际读到的那张，验收时要区分。
- 这一套解决了 NRD 源码里 `TODO: confidence is for previous frame` 那个坐标错位，不需要照抄 RTXDI 的当代帧坐标输入。

### 与 RTXDI 的差异（置信度侧）

| 编号 | RTXDI | 当前 | 状态 |
| --- | --- | --- | --- |
| C1 空间滤波 | 4 趟 à-trous，`step = 1<<passIndex`（1/2/4/8），3×3 三角核，除以权重和，两张梯度缓冲 ping-pong | 原始梯度直读 | **暂时关闭**，待原始梯度定位完成后恢复 |
| C2 映射 | `reference += darknessBias`、先 `max(g, 0)`、从探针分辨率**双线性升采样**、`pow(·, sensitivity)` | 同左 | **已实现** |
| C3 时域滤波 | 读上一帧置信度（按运动矢量重投影），在 `pow(x, 0.25)` 空间 `lerp(prev, cur, blendFactor)` | 同左，读图走 `ReadPreviousImage` | **已实现** |
| C4 参数 | `darknessBias` / `sensitivity` / `blendFactor` 独立可调 | shader 顶部常量 | 待接 `DenoisingSettings` |
| D1 坐标 | 直接交当前帧坐标，靠 NRD 自己在 prevUV 采样 | 散射到 prevUV | 不对齐，当前做法更正确 |
| D2 存储 | `GRAD_STORAGE_SCALE` + clamp、亮度 FP16 往返 | RGBA32F 存原始值 | 不对齐，那是他们 FP16 存储的补偿 |

C3 不只是平滑：灯开关这类单帧事件只产生一帧梯度，立即重置会因为 ReSTIR 那一帧的偏差出现 "black dip"，参考实现用极短历史的时域滤波把失效摊到几帧。

### 对齐顺序

1. **G1–G4、C2、C3 已接入**。双向复测、置信度映射和短时域平滑都已工作。
2. **C1**。定位相机移动时的原始梯度残差，再恢复四趟空间滤波并复查轮廓和运动阴影。
3. **C4、G5**。滤波参数接入 `DenoisingSettings`。发光网格按第 2 节的几何和纹理历史约定接入。

## 6. 静态场景置信度不收敛的定位（2026-12-01）

### 修复前的现象

静止场景里置信度长期停在低位不收敛。`Gradient` 视图整片品红，即 `Δdiff/refDiff` 和 `Δspec/refSpec` 都接近 1；`Confidence` 视图左下半绿（specular distrust）、右上偏红（diffuse distrust）。

### 排查手段

`LightHistoryProbeCounterClear` / `LightHistoryProbeCounters` 一组原子计数器，由 `LightHistoryProbeCounterReadback` 拷到 `Host + Read` 的池里读回，每 120 帧打一行日志。`EvaluateProbe` 的每个出口各记一次，用来逐层排除假设。这套东西定位完已经移除，需要时按同一模式重建。

### 逐层排除

| 假设 | 证据 | 结论 |
| --- | --- | --- |
| 灯光重建失败 / 背对 / 灯缺失 / 零辐射 | 四个出口计数恒为 0 | 排除 |
| 射线自交通常导致目标帧被判遮挡 | `occluded = 96 / 88366` | 无法解释当时的大面积满额梯度 |
| 分流逻辑本身有错 | `evaluated = traced + noRay` 精确成立 | 排除 |
| NaN 污染 | `nan = 0` | 排除 |
| 满额差异另有来源 | `fullChange` 与 `noRay` 精确相等 | 收敛到"目标帧 BRDF 算出来是 0" |
| 是视线还是灯光导致的那 0 | `facingLight = 0`，`facingEye = noRay` 精确相等 | 是 `dot(N, V) <= 0` |
| 哪条复测分支触发 | `facingEyeCurrent = 0`，`facingEyePrevious` 等于全部 | 异常集中在使用上一帧相机的分支。按当时 shader 的 `targetPrevious = !probe.FromPrevious`，它对应本帧样本向上一帧复测 |

### 根因

`LightHistoryGradient.hlsl` 里上一帧相机位置是这样推的：

```hlsl
-mul(view.prevView[3].xyz, (float3x3)view.prevView)
```

全工程着色器统一用 `mul(M, v)`（列向量约定，见 `GBuffer.hlsl` 的 `mul(view.viewProjection, worldPosition)`、`DirectLighting.hlsl` 的 `mul(view.invView, ...)`），所以世界→视图矩阵的平移分量在**最后一列**，而 `[3].xyz` 取的是最后一行——刚体变换的最后一行是 `(0, 0, 0, 1)`。

于是上一帧相机被算成了**世界原点**：`V = normalize(worldOrigin − position)`，方向几乎与表面相切，`dot(N, V)` 在 0 附近摆动。平面就在原点附近，所以一多半落在负侧，直接返回零 BRDF，梯度等于缓存值本身，比值精确为 1。

通过 `dot(N, V)` 的那部分同样用错了 `V`，GGX 波瓣整瓣偏差，这才是"specular 系统性失真、diffuse 几乎不动"的来源。

### 本轮修复

- 从 C++ 上传 `prevInvView`，用 `mul(invView, viewOrigin)` 或对应的上一帧矩阵求相机位置。BRDF 使用来源帧相机和原始采样点计算 `V`。旧采样点用其实际光栅像素、历史深度和上一帧 jitter 反投影。 [视图数据上传](../Engine/Code/RunTime/Feature/Render/Binding/View/ViewBindingSystem.cpp#L93-L95) · [来源帧视线](../Engine/Asset/Shaders/Lighting/LightHistoryGradient.hlsl#L128-L145)
- 旧样本向本帧复测时，在它原来的世界位置上加接收面位移。静止时这段位移应为零，前后两帧的亚像素光栅落点差异不会直接进入复测位置。 [接收点搬运](../Engine/Asset/Shaders/Lighting/LightHistoryGradient.hlsl#L146-L151)
- `Gradient` 视图用红色显示镜面相对梯度、蓝色显示漫反射相对梯度，两路都变化时显示紫色。去掉了绿色镜面占比，并暂时关闭四趟空间滤波。原来的步长 1/2/4/8 会让单个探针的差值覆盖约 `62×62` 个渲染像素，关闭后可直接看到产生差值的 `2×2` 探针。 [调试颜色映射](../Engine/Asset/Shaders/DebugDisplay/DebugDisplay.hlsl#L83-L97)

### 编辑器验证与待查现象

- 在方向光加面光源的场景中，相机和场景静止时，原始梯度大部分回到接近黑色，置信度完全收敛。移动投影物体、开关或调整灯光以及移动面光源的观察结果符合预期。
- **已修**：几何法线和阴影起点偏移改为持久化，复测按样本来源帧取用。此前这两项用当前帧近似，球体轮廓和移动接收面会出现亮紫点；改为各帧各用各的之后轮廓紫点消失。方向光与面光源两张图各多一份常驻历史。
- **遗留：仅移动相机时，静止平面内部仍会闪紫色点。** 灯光和 TLAS 已按目标帧绑定，快速路径（运动量与上一帧投影一致时直接复用当前世界点）在静止接收面上是精确的，所以问题只可能出在它失配后的回退路径上。 [静止接收点判断](../Engine/Asset/Shaders/Lighting/LightHistoryGradient.hlsl#L83-L122) · [射线起点](../Engine/Asset/Shaders/Lib/RayTracing/RayTracingLighting.hlsli#L27-L39)

  试过两种改法：

  | 改法 | 结果 |
  | --- | --- |
  | 回退路径的深度沿视线往相机侧推一个 `VelocityDepthQuantizationError` 界 | **保留**。理论上消除了"点落到表面内侧"，实际未消除紫点，说明回退路径不是（唯一）原因 |
  | 回退路径改用上一帧深度缓冲在 `previousPixel` 的实测值 | 更严重，**已回退** |

  第二种更严重这一结果本身有信息量：如果 `previousPixel` 上读到的深度和这个表面无关，说明配对可能选到了相邻表面，那根因在配对而不是在重建。下一步若要继续查，先按第 6 节的办法恢复计数器，看该条件下 `visible` / `occluded` / `noRay` 的分布——能直接区分"射线打到自己"和"贡献本来为零"；再验证 `PreviousViewUV` 反投影回 `previousPixel` 的落点是否就是当前像素的对应位置。

  影响评估：只在相机运动时出现，静止时完全收敛；空间滤波恢复后单个探针的差值会被摊平，量级可控，按遗留处理。原始梯度稳定后再恢复 à-trous。

- 两侧梯度都比较灯光采样分支。最终镜面信号额外包含 GGX 分支，这会限制置信度覆盖到的高光变化。 [缓存亮度定义](../Engine/Asset/Shaders/Lib/RayTracing/RayTracingDirectLighting.hlsli#L117-L130)

## 实施时确定的细节

滤波参数在接入时结合 GPU capture 和静态场景的误触发结果确定，也就是 C4 的 `darknessBias` / `sensitivity` / `blendFactor`。

## 验收

- 静止相机下分别开灯、关灯和移动灯。对比常量置信度，检查 RELAX 输出的拖尾持续帧数。
- 固定网格拓扑，依次移动发光网格、改变发光颜色和强度、关灯或删除。检查双向复测读取各帧独立的光源参数，并验证删除最高活动槽时上一帧样本仍可读取。
- 固定灯光并移动遮挡物，分别验证遮挡出现和消失时的响应，覆盖两个复测方向。
- 在静态场景和仅相机移动的场景中检查误触发。验证关闭 TAA、首帧和分辨率切换时的行为。
- 用同一段场景记录复测和滤波新增的 GPU 时间，同时对比稳定区域的噪声。
