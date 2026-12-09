# glTF 测试场景清单

> 用途：给 SparkEngine 建立一套固定的「效果 / 性能 / 正确性」调试资产集。
> 原则：全部使用 glTF 2.0（引擎唯一支持的资产格式），优先选择官方或有明确许可的来源。
> 最后核对：2026-12-09

## 0. 存放与约定

- 资产目录建议 `SandBox/Asset/Model/TestScenes/<SceneName>/`，与现有 `SandBox/Asset/Model/PathTracer/` 并列。
- **大资产不要进 git**（Sponza 约 100 MB、Bistro 约 1 GB 级）。用 `.gitignore` 排除，或 Git LFS。仓库里只保留本文档 + 每个场景的 `manifest.json`（来源 URL、版本/commit、许可证）。
- 每个场景保留**一张基准截图 + 固定相机参数**（eye/target/fov），否则「效果是否回归」无法判断。
- 下载后先过一遍 [glTF-Validator](https://github.com/KhronosGroup/glTF-Validator)，把资产本身的问题和引擎的问题区分开。

## 1. Khronos glTF-Sample-Assets（首选，覆盖最全）

- 仓库：<https://github.com/KhronosGroup/glTF-Sample-Assets>（约 1.7 GB，含全部模型的所有变体）
- 在线预览（可作为「正确渲染」的参照）：<https://github.khronos.org/glTF-Sample-Viewer-Release/>
- 每个模型通常提供 `glTF`（外部 .bin + 纹理）、`glTF-Binary`（.glb）、`glTF-Embedded`（base64 内嵌），部分还有 `glTF-Draco` / `glTF-Quantized` / `glTF-KTX-BasisU`，正好用来测不同加载路径。

### 1.1 效果 / 材质

| 模型 | 覆盖点 |
|---|---|
| `MetalRoughSpheres` / `MetalRoughSpheresNoTextures` | 金属度-粗糙度 BRDF 是否物理正确（最重要的单张图） |
| `CompareMetallic` / `CompareRoughness` / `CompareNormal` / `CompareAmbientOcclusion` | 逐项对照：同一物体的不同参数版本并排 |
| `DamagedHelmet` | 经典 PBR 全通道（albedo/normal/MR/AO/emissive） |
| `FlightHelmet` | 多材质、多张 2K/4K 纹理、无 KHR 扩展的老派资产 |
| `SciFiHelmet` / `ToyCar` / `WaterBottle` / `BoomBox` | 中小型 PBR 资产，适合快速迭代 |
| `ABeautifulGame` | 高密度 PBR + transmission + volume，视觉参考价值高 |
| `ClearCoatTest` / `ClearcoatWicker` | KHR_materials_clearcoat |
| `SheenChair` / `SheenCloth` / `SheenWoodLeatherSofa` | KHR_materials_sheen（布料） |
| `IridescenceLamp` / `IridescentDishWithOlives` | KHR_materials_iridescence |
| `TransmissionTest` / `TransmissionRoughnessTest` / `GlassHurricaneCandleHolder` / `MosquitoInAmber` | KHR_materials_transmission + ior + volume（需要背景 pass / 折射方案） |
| `StainedGlassLamp` / `DiffuseTransmissionPlant` | 彩色透射、薄壁透光 |
| `EmissiveStrengthTest` / `PotOfCoals` | 高动态范围自发光 → tonemapping / bloom 的正确性 |
| `AnisotropyBarnLamp` | KHR_materials_anisotropy |
| `MaterialsVariantsShoe` / `CarConcept` / `ChronographWatch` | KHR_materials_variants（材质切换） |

### 1.2 几何 / 贴图 / 管线正确性（加载器健壮性）

| 模型 | 覆盖点 |
|---|---|
| `Triangle` / `TriangleWithoutIndices` / `Box` / `SimpleMeshes` | 冒烟测试：最小可渲染单元 |
| `BoxInterleaved` | 交错顶点缓冲 |
| `NormalTangentTest` / `NormalTangentMirrorTest` | 自动生成切线 vs 资产自带切线 |
| `TextureCoordinateTest` / `MultiUVTest` / `TextureTransformMultiTest` | UV 方向、第二套 UV、KHR_texture_transform |
| `TextureEncodingTest` / `TextureLinearInterpolationTest` | sRGB 解码时机（在 sRGB 空间插值是错的） |
| `TextureSettingsTest` / `TwoSidedPlane` | 单/双面、wrap/filter |
| `AlphaBlendModeTest` / `CompareAlphaCoverage` | OPAQUE / MASK / BLEND、alpha coverage |
| `VertexColorTest` / `BoxVertexColors` | 顶点色 |
| `NegativeScaleTest` | 负缩放 → 是否自动翻转绕序 / 法线 |
| `SimpleSparseAccessor` | sparse accessor |
| `PrimitiveModeNormalsTest` | points / lines / triangles |
| `MultipleScenes` / `Cameras` / `OrientationTest` | 多 scene、相机节点、节点变换语义 |
| `BoxTexturedNonPowerOfTwo` | NPOT 纹理 |
| `Unicode❤♻Test` / `Box With Spaces` | 文件名/材质名编码、URI 转义 |
| `SimpleInstancing` | EXT_mesh_gpu_instancing |

### 1.3 动画 / 蒙皮 / Morph

| 模型 | 覆盖点 |
|---|---|
| `RiggedSimple` / `SimpleSkin` | 最小蒙皮用例，先跑这个 |
| `RiggedFigure` / `CesiumMan` | 标准骨骼动画 |
| `BrainStem` / `RecursiveSkeletons` | 多骨骼、递归骨架、mesh 复用 |
| `Fox` | 多段动画循环（Survey / Walk / Run） |
| `InterpolationTest` | LINEAR / STEP / CUBICSPLINE 三种插值 |
| `AnimatedMorphCube` / `SimpleMorph` | 基础 morph target |
| `MorphPrimitivesTest` / `MorphStressTest` | 多 primitive / 8 个 morph target 的上限与性能 |

### 1.4 下载

只要其中几个模型（推荐，避免 1.7 GB 全量克隆）：

```powershell
git clone --filter=blob:none --sparse https://github.com/KhronosGroup/glTF-Sample-Assets.git gltf-samples
cd gltf-samples
git sparse-checkout set `
  Models/DamagedHelmet Models/FlightHelmet Models/MetalRoughSpheres `
  Models/MetalRoughSpheresNoTextures Models/ToyCar Models/ABeautifulGame `
  Models/Sponza Models/TransmissionTest Models/CesiumMan Models/BrainStem
```

只想要单个 GLB 时直接拉 raw（把模型名和变体名替换掉即可）：

```powershell
$base = 'https://raw.githubusercontent.com/KhronosGroup/glTF-Sample-Assets/main/Models'
Invoke-WebRequest "$base/DamagedHelmet/glTF-Binary/DamagedHelmet.glb" -OutFile DamagedHelmet.glb
```

> 注意：`Sponza` 在仓库里**只有 `glTF` 目录**（.gltf + .bin + 外部纹理），没有 GLB 版本——正好用来测 URI 解析与相对路径。

## 2. 大场景 / 性能基准

| 场景 | 来源 | 用途 | 备注 |
|---|---|---|---|
| **Sponza** | glTF-Sample-Assets 内 `Models/Sponza` | 室内、多光源、阴影、SSAO/GI、光追对照的行业默认场景 | 262,267 三角形 / 184,330 顶点 / 103 mesh / 69 纹理；单文件 .gltf + 外部 bin/纹理 |
| **Amazon Lumberyard Bistro（glTF 版）** | <https://github.com/zeux/niagara_bistro> | 数千个物体、海量 draw call、室内外混合、GPU-driven / 剔除 / 批处理的主战场 | 外景 2,832,120 三角形、内景 1,046,609（含酒瓶 1,293,691）、约 3,880 个 mesh；`bistro.gltf`(4.8 MB) + `bistro.bin`(95 MB) + `textures/`（**DDS/BC 压缩纹理**，不是标准 glTF 图片，DX12 侧反而好接，但要单独支持） |
| **Bistro 原始资产** | <https://developer.nvidia.com/orca/amazon-lumberyard-bistro> | 需要原始 FBX / 高清纹理时用，Blender 重导出为 glTF | CC-BY 4.0；数 GB，转换耗时长 |
| **VirtualCity** | glTF-Sample-Assets | 城市级大场景、大量重复物体 | 3DRT 提供，注意其许可证 |
| **ABeautifulGame** | glTF-Sample-Assets | 高密度网格 + 复杂材质，测试带宽与过绘制 | 视觉目标很高的对照资产 |
| **CarConcept / ChronographWatch / CommercialRefrigerator** | glTF-Sample-Assets | 现代高质量商品资产，纹理压力大 | 适合纹理流送/压缩测试 |

### 2.1 Sponza vs Bistro：复杂度对比

| 维度 | Sponza | Bistro（外景） | 倍数 |
|---|---|---|---|
| 三角形 | 262,267 | 2,832,120 | ≈ 10.8× |
| 顶点 | 184,330 | —（千万级） | — |
| mesh / 对象数 | 103 | ≈ 3,880（实例化去重后 1,188 个唯一 mesh） | ≈ 38× |
| draw call（全可见） | 约 100 | 数千 | ≈ 30× |
| 纹理 | 69 张，多为 1K/2K | 数百张 2K/4K，DDS/BC | 数量与显存都大一个量级 |
| 场景结构 | 单个中庭，扁平节点树 | 室内 + 室外两个子场景，深层节点树，大量重复小物件 | — |
| 磁盘 | 约 100 MB | 1 GB 级 | — |

结论：**Bistro 在「规模」上全面复杂得多**，是真正的压力测试；Sponza 属于中等规模，但**光照更难调对**（纯 IBL 间接光、拱廊光斑、alpha-masked 织物、大面积过绘制），是效果回归的首选。

两者的难度点不重合，所以都要留：

- Sponza：验证「渲染结果对不对」。加载快、视觉目标明确、社区参考图多。
- Bistro：验证「管线扛不扛得住」。3,880 个 mesh 会同时压到场景遍历、视锥/遮挡剔除、描述符分配、上传队列、DMA 池和显存占用上——GPU-driven 管线要解决的就是这些问题。

### 2.2 Bistro 算不算「合理的游戏场景规模」

部分算，要分开看：

| 维度 | Bistro | 典型 PC 高配游戏一帧 | 判断 |
|---|---|---|---|
| 三角形 | 外景 283 万 / 内景 105 万 | 1–5 M（开 LOD + 剔除后） | 量级对得上，偏高 |
| 对象 / draw call | 约 3,880 | 千级（合批/实例化后） | 偏高，但正是 GPU-driven 的压测规模 |
| 纹理常驻 | 约 1 GB（BC 压缩 DDS） | 整关 2–6 GB，带流送与 mip 预算 | 密度合理，但全量常驻不像游戏 |
| LOD / 遮挡剔除 | 无 | 必备 | **不像游戏** |
| 动态内容 | 基本没有（无蒙皮角色、无粒子、无动态光源） | 大量 | **不像游戏** |

一句话：Bistro 相当于「一个游戏地点、没做任何优化、并且全部常驻」的版本——几何与材质密度是可信的游戏量级，但提交次数、常驻预算和内容组成都偏压力测试。

要得到真正像「游戏帧」的负载，可以把 Bistro 当底板，再叠加：10~20 个蒙皮角色实例、2~3 个会动的光源、几层粒子/透明 quad。这样 CPU/GPU 的瓶颈分布才接近真实游戏帧。

### 2.3 Bistro 的替代场景（引擎暂不支持 DDS 时）

**前提**：Bistro 的纹理从来只有 DDS 版本，原始 PNG 未公开（zeux 已确认）；任何「PNG 版 Bistro」都是 DDS 转出来的。所以不存在官方的标准纹理版本。

#### 路线 A：换规模对得上的场景（需一次 Blender 转换，转完即 PNG/JPEG）

| 场景 | 规模 | 特点 | 许可 | 来源 |
|---|---|---|---|---|
| **UE4 Sun Temple** | 0.6 M 三角形 / 1.64 M 顶点 | 室内 + 室外，材质丰富；本来就是按游戏预算做的 UE4 关卡，比 Bistro 更接近「合理游戏场景」 | CC BY-NC-SA 4.0（不可商用） | [ORCA](https://developer.nvidia.com/ue4-sun-temple)（FBX） |
| **NVIDIA Emerald Square** | 10.0 M 三角形 | 城市广场，比 Bistro 更重，极限压力测试 | CC BY-NC-SA 3.0（不可商用） | [ORCA](https://developer.nvidia.com/orca/nvidia-emerald-square)（FBX） |
| **San Miguel 2.0** | 约 2 M 级 | 别墅室内外，光照复杂 | 需自行确认 | [McGuire 归档](https://casual-effects.com/data/)（FBX/OBJ） |
| **SpeedTree 植被包** | — | 专门压 alpha 植被与过绘制 | ORCA | [ORCA](https://developer.nvidia.com/orca/speedtree) |

转换注意：Blender 导出时选 `Image Format: Automatic`，纹理会被重新编码成 PNG/JPEG；几千个物体的场景会变成几千个 node，导出很慢。

#### 路线 B：现成 glTF + 标准纹理（可直接加载，但规模偏小）

| 场景 | 规模 | 用途 | 许可 |
|---|---|---|---|
| `VirtualCity` | GLB 仅 3 MB，低模城市 | 测「大量小物件 + 多材质」的结构性负载，**几何量很小，不能替代 Bistro** | 3DRT 测试许可 |
| `ABeautifulGame` | 高密度但只是单个棋盘 | transmission / volume 的材质压力 | CC BY 4.0 |
| `Ludicon Sponza（PBR）` | 262 K 三角形 | 用 Themaister 的高质量 PBR 纹理替换原版，材质更接近现代游戏 | Cryengine 许可 |
| **`classroom2`**（Blender Classroom 的 glTF 版） | 约 428 K 三角形 / 330 mesh / 78 材质 / 99 纹理 | 单 GLB、纹理内嵌、带相机与参考渲染图；用了 transmission / emissive_strength / ior / lights_punctual | **CC0** |
| Bitterli 系列（`kitchen` / `living-room` / `bathroom` / `house` / `modern-hall` / `staircase`） | 数十万级 | 全部是转换好的 glTF，带 Cycles 参考图与 `conversion.yaml`（几何/材质/灯光统计） | CC-BY-3.0 |

> 这些场景来自 [ErfanMo77/gltf-research-scenes](https://github.com/ErfanMo77/gltf-research-scenes)：它把 Bitterli / PBRT 常见研究场景都转成了 glTF，每个场景附参考渲染图与转换报告。注意仓库用 **Git LFS**，clone 前装 `git-lfs`，或直接下 latest release。它也是目前「标准纹理 + 中等规模室内场景」最省事的来源。

#### 路线 C：不换场景，处理 DDS

1. **批量转 PNG**：`texconv`（DirectXTex）转换 + 改写 `bistro.gltf` 的 image URI。代价：文件体积暴涨、运行时解码 PNG、显存从 BC 变 RGBA8（约 4×）——**显存/带宽指标永久失真**，draw call 与三角形数不受影响。
2. **加 DDS/BC 加载器（推荐）**：BC1/3/5/7 + mip 链，接 DirectXTex 即可，几百行。DX12 上 BC 本来就是纹理的终局格式，而且 `KHR_texture_basisu` 的 KTX2 最终也要转码到 BC——这条路迟早要走，比维护一个 PNG 版 Bistro 划算。

## 3. IBL / 环境光照

- **Khronos 官方环境贴图**：<https://github.com/KhronosGroup/glTF-Sample-Environments>
  含 `neutral` / `papermill` / `ennis` / `doge2` / `field` / `pisa` / `helipad` / `chromatic` / `directional` / `footprint_court`，每个有 `.hdr` 全景 + 预过滤好的 cubemap/LUT，和官方 Sample Viewer 的观感一致。
- **预过滤工具**：<https://github.com/KhronosGroup/glTF-IBL-Sampler>（生成 irradiance / specular mip 链，可直接作为引擎 IBL 的参考实现）
- **Poly Haven**：<https://polyhaven.com/hdris>（CC0，4K/8K HDR；模型也提供 glTF 下载）
- 校验用资产：`MetalRoughSpheresNoTextures` + 环境贴图 = 最省事的 BRDF/IBL 联调组合。

```powershell
git clone --depth 1 https://github.com/KhronosGroup/glTF-Sample-Environments.git
```

## 4. 需要转换的经典场景（非 glTF 原生）

这些是图形学论文/工业界的通用 benchmark，但原始格式是 OBJ/FBX/`.blend`，需要用 Blender 转成 glTF（导出时注意：+Y up、单位、切线、纹理打包）。

| 场景 | 来源 | 说明 |
|---|---|---|
| Blender Demo Files：`Classroom` / `Forest` / `Barbershop` / `Lone Monk` / `Splash` | <https://www.blender.org/download/demo-files/> | 质量极高、几何与材质都复杂；`Classroom` 是很好的综合性能测试 |
| San Miguel / Crytek Sponza / Sibenik / Breakroom | <https://casual-effects.com/data/> | Morgan McGuire 的经典场景库，OBJ/FBX 为主 |
| Intel Sponza / Sun Temple | Intel 图形样例页 | 老牌 but 仍有参考价值的室内场景 |
| PBRT v3/v4 场景 | <https://pbrt.org/scenes-v3.html> | 有参考渲染图，适合验证路径追踪/GI 的收敛 |
| Cornell Box | 本仓库已有 `SandBox/Asset/Model/PathTracer/CornellBox.gltf` | 光追正确性的最小闭式对照（已知解析解） |

> 转换经验：Bistro / San Miguel 这类场景动辄几千个 mesh，Blender 直接导出会得到几千个 node。如果要压测 GPU-driven，建议先用 [gltf-transform](https://gltf-transform.dev/) 做 `join` / `instance` 合并，再对比合并前后的差异——这本身就是一项有价值的引擎能力测试。

## 5. 配套工具

| 工具 | 用途 |
|---|---|
| [glTF Sample Viewer](https://github.khronos.org/glTF-Sample-Viewer-Release/) | 官方参考渲染，判定「是我们渲染错了还是资产就这样」 |
| [glTF Validator](https://github.com/KhronosGroup/glTF-Validator) | 资产合法性检查（`gltf-validator` CLI / 在线版） |
| [gltf-transform](https://gltf-transform.dev/) | 压缩（Draco / meshopt / KTX2）、缩放纹理、合并节点、转 GLB |
| [Babylon Sandbox](https://sandbox.babylonjs.com/) / [three.js editor](https://threejs.org/editor/) | 快速三方对照 |
| Blender | 一切非 glTF 资产的转换入口 |
| PIX / Nsight Graphics / RenderDoc | 逐 pass 的 GPU 时间与 draw call 归因 |

## 6. 建议的「黄金场景集」

先固定这 10 个，覆盖 90% 的日常回归；其余按需引入。

| # | 场景 | 主要验证 |
|---|---|---|
| 1 | `Box` / `BoxTextured` | 加载 → 上传 → 绘制的最小闭环 |
| 2 | `MetalRoughSpheresNoTextures` | BRDF 与 IBL 的物理正确性 |
| 3 | `DamagedHelmet` | 完整 PBR 材质与法线贴图 |
| 4 | `FlightHelmet` | 多材质、大纹理、绑定/描述符压力 |
| 5 | `ToyCar` 或 `ABeautifulGame` | clearcoat / transmission / sheen 等扩展材质 |
| 6 | `Sponza` | 室内多光源、阴影、GI、光追对照 |
| 7 | `Bistro` | 大规模 draw call、GPU-driven、剔除、流送 |
| 8 | `CesiumMan` + `BrainStem` | 蒙皮动画（单骨骼 / 多骨骼） |
| 9 | `glTF-Sample-Environments/neutral` | IBL 管线（预过滤、mip、LUT） |
| 10 | `AlphaBlendModeTest` | 半透明排序与 alpha mode |

**每次跑基准都要记录的指标**（写进 `manifest.json` 或单独的 csv）：

- GPU：帧时间、各 pass 时间（timestamp query）、PSO 切换数、RT/DS 切换数
- 几何：draw call、instance 数、三角形/顶点数、屏幕空间过绘制率
- 内存：纹理/RT/buffer 占用、transient pool 峰值、D3D12MA 各 pool 用量
- CPU：场景遍历、剔除、命令录制、上传（`QueueTransfer`）耗时
- 加载：首帧时间、解码（PNG/JPEG/KTX2/DDS）耗时、上传带宽

## 7. 许可证注意

- `glTF-Sample-Assets` 每个模型目录下有独立 `LICENSE.md`，务必随资产一起保留。个别模型带有限制：
  - `Sponza`：Cryengine Limited License Agreement（Crytek）
  - `DamagedHelmet`：含 CC BY-NC 4.0 部分（原模型）
  - `VirtualCity`：3DRT 的测试专用许可
- `Amazon Lumberyard Bistro`：NVIDIA ORCA 标注为 **CC-BY 4.0**，可再分发但必须署名（引用格式见 ORCA 页面）。
- Poly Haven：CC0。
- 转换产物（Blender → glTF）的许可跟随原资产，同样别进公开仓库。
