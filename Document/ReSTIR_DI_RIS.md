# ReSTIR DI

## 前置知识

RIS（Resampled Importance Sampling）先评估一组便宜的候选，再按权重抽出一个样本做完整评估。用在直接光照里，就是先估计几个灯光样本对当前着色点的重要性，再给选中的样本打一条阴影射线。最后用整组候选的权重校正这次光照估计。

以下讨论一个着色点、一组从同一分布独立生成的候选、一个最终样本。对应 ReSTIR 原论文 §2.1 的基本 RIS，以及 §3.1 在同一着色点上的流式 RIS。 [ReSTIR 原论文 §2.1–3.1](https://cs.dartmouth.edu/~wjarosz/publications/bitterli20spatiotemporal-small.pdf#page=3)

### 1. 普通重要性采样

设 $x$ 是一个灯光样本。以面光源为例，它包含灯的身份和灯面上的采样点。$f(x)$ 是该样本对当前着色点的完整贡献，包含发光、材质响应、几何项和可见性。直接光照是这些贡献在采样域 $\Omega$ 上的积分。

$$
L = \int_\Omega f(x)\,\mathrm d\mu(x)
$$

普通重要性采样从容易抽样的源分布 $p$ 抽出 $X$，用 $f(X)/p(X)$ 估计 $L$。除以 $p(X)$ 是为了补偿抽样频率。拿离散选灯来说，一盏灯只有 $1/10$ 的概率被选中，选中时就让它贡献十倍。只要采样覆盖所有有贡献的样本，多次估计的平均值就会收敛到正确的光照。

按灯的功率抽样很方便，但灯的功率无法反映每个着色点的材质、距离和入射方向。比如一盏很亮的灯刚好偏离当前像素的镜面高光，实际贡献仍然很小。RIS 在源分布给出的候选里再抽一次，这时可以把当前着色点的信息用进来。 [ReSTIR 原论文 §2](https://cs.dartmouth.edu/~wjarosz/publications/bitterli20spatiotemporal-small.pdf#page=3)

### 2. 候选生成、重采样和最终权重

| 符号 | 含义 |
| --- | --- |
| $p(x)$ | 源分布。生成候选时的概率密度，离散选灯时是概率质量。 |
| $\hat p(x)$ | 目标函数。给候选打分的非负标量，例如未遮挡 RGB 贡献的亮度。只需能求值，无需归一化。 |
| $f(x)$ | 完整贡献。可以是 RGB，包含阴影射线确定的可见性。 |

$p$ 和 $f$ 要以同一采样域和测度为准。例如，对面光源按面积积分时，源密度包含选中该灯的概率和给定该灯时的面上采样密度。

1. **生成候选。** 从 $p$ 独立抽 $M$ 次，得到 $x_1,\dots,x_M$。
2. **按权重重抽。** 每个候选的重采样权重是 $w_i=\hat p(x_i)/p(x_i)$，权重和是 $S=\sum_i w_i$。给定本组候选，以 $w_i/S$ 的概率抽中第 $i$ 个槽位，记抽中的样本为 $Y$。同一盏灯可以出现在多个槽位里。
3. **评估选中的样本。** 打阴影射线得到 $f(Y)$，再乘最终贡献权重 $W$。

$$
\widehat L_{\mathrm{RIS}}=f(Y)\,W,
\qquad
W=\frac{S}{M\,\hat p(Y)}
$$

候选权重里的 $1/p(x_i)$ 补偿候选的出现频率。目标评分相同的两个候选中，更容易被源分布抽到的那个，每次出现时的权重更小。$w_i$ 是单个候选的重采样权重，$w_i/S$ 是给定候选组时选中它的概率，$W$ 则是最终光照的乘数。候选数量有限时，$Y$ 的分布通常只是归一化目标分布的近似，$W$ 用本组的权重和完成校正。 [ReSTIR 原论文式 (5)–(6)](https://cs.dartmouth.edu/~wjarosz/publications/bitterli20spatiotemporal-small.pdf#page=3)

### 3. 两盏灯的手算例子

简化为两盏离散光源，每次生成候选时，抽到 A、B 的概率各为 $1/2$。目标评分使用未遮挡贡献。A 被遮挡，B 可见，所以真实光照是 $0+9=9$。

| 灯 | 源概率 $p$ | 未遮挡贡献 $\hat p$ | 实际贡献 $f$ | 候选权重 $w=\hat p/p$ |
| --- | ---: | ---: | ---: | ---: |
| A | $1/2$ | $1$ | $0$ | $2$ |
| B | $1/2$ | $9$ | $9$ | $18$ |

假设生成的两个候选恰好一个是 A、一个是 B。此时 $M=2$，$S=2+18=20$。

- 抽中 A 的概率是 $2/20=10\%$。阴影射线判断 A 被遮挡，本次估计值是 $0$。
- 抽中 B 的概率是 $18/20=90\%$。B 可见，本次估计值是 $9\times 20/(2\times 9)=10$。

固定这组候选，反复重抽时的平均值是 $0.1\times0+0.9\times10=9$。如果两个候选都是 B，两个槽位各占 $50\%$，选中的灯一定是 B，此时 $S=36$，估计值是 $18$。如果两个候选都是 A，估计值就是 $0$。这三类候选组出现的概率分别是 $1/2$、$1/4$ 和 $1/4$，对候选组也取平均，结果仍然是 $9$。

### 4. 为什么这个估计是无偏的

先固定候选组，只对最后一次重采样取平均。对于每个权重为正的候选，用它的抽中概率乘以抽中后的输出，再相加。

$$
\begin{aligned}
\mathbb E[\widehat L_{\mathrm{RIS}}\mid x_1,\ldots,x_M]
&=\sum_{i:\,w_i>0}
\frac{\hat p(x_i)}{p(x_i)\,S}
\frac{f(x_i)\,S}{M\,\hat p(x_i)} \\
&=\frac1M\sum_{i=1}^{M}\frac{f(x_i)}{p(x_i)}.
\end{aligned}
$$

式中的 $S$ 和 $\hat p(x_i)$ 都约掉了。右边是对同一组的每个候选都做完整评估得到的普通重要性采样平均值。RIS 只做一次完整评估，就保住了这组结果的条件期望。再对候选生成过程求期望，得到 $\mathbb E[\widehat L_{\mathrm{RIS}}]=L$。

推导要求 $M\ge 1$，且凡是 $f(x)\ne 0$ 的地方，$p(x)$ 和 $\hat p(x)$ 都为正。满足这个覆盖条件时，零权重候选的真实贡献也为零，所以可以把它们补进最后一个求和。如果整组权重都是零，本组直接输出零。$M$ 仍然计入本组所有从 $p$ 生成的候选。

- 当 $M=1$ 且候选权重为正时，唯一的候选直接入选，$\hat p$ 约掉，估计量退化为 $f(Y)/p(Y)$。
- 把所有 $\hat p(x)$ 同时乘以一个正的常数，$w_i/S$ 和 $W$ 都保持不变，所以目标函数无需归一化。

[Talbot 等人的 RIS 论文 §4](https://diglib.eg.org/server/api/core/bitstreams/0205c190-16aa-4f85-a26f-c7b3220683b9/content#page=3)

### 5. 直接光照的成本和方差

RIS 的收益取决于候选评分和完整评估之间有多大的成本差，以及评分能多好地预测真实贡献。用未遮挡贡献做评分时，可以让很多候选先经过发光、材质和几何项的评估，最后只对一个样本查询可见性。对同样一次可见性查询的预算，好的评分能让射线更常花在贡献较大的样本上。

很亮但经常被挡住的灯可能取得很高的评分，然后在最终评估时贡献零。这会留下噪声。增加候选数能让选择更接近归一化后的目标分布，效果仍取决于目标函数和真实贡献有多接近。 [ReSTIR 原论文 §3.1](https://cs.dartmouth.edu/~wjarosz/publications/bitterli20spatiotemporal-small.pdf#page=5) · [RTXDI 目标函数说明](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Doc/NoiseAndBias.md#target-pdf)

### 6. 加权蓄水池采样

加权蓄水池采样（Weighted Reservoir Sampling，WRS）让 RIS 可以一边生成候选，一边抽样。以论文中只保留一个样本的版本为例，给定同一组候选及其权重，处理完后，每个候选被留下的概率恰好等于先存下整组候选、再按权重抽一次的概率。RIS 提供候选权重 $w_i=\hat p(x_i)/p(x_i)$，蓄水池按这些权重执行抽样。 [ReSTIR 原论文 §2.2](https://cs.dartmouth.edu/~wjarosz/publications/bitterli20spatiotemporal-small.pdf#page=4)

#### 6.1 每来一个候选，怎么更新

蓄水池初始为空，累计权重 $S=0$。每收到一个权重为 $w$ 的候选 $x$，先把 $w$ 加进 $S$。若 $S>0$，以 $w/S$ 的概率令当前样本 $Y\leftarrow x$，其余情况下保留当前样本。具体做法是抽一个均匀随机数 $u\in[0,1)$，在 $u<w/S$ 时替换。

第一个正权重候选到达时，$S=w$，它一定会入选。权重为零的候选不会被选中。**替换样本只改 $Y$，之前输入的权重依然留在 $S$ 里。** 当前样本代表整组已处理的候选，因此新候选的替换概率取决于前面所有候选的累计权重。 [ReSTIR 原论文算法 2](https://cs.dartmouth.edu/~wjarosz/publications/bitterli20spatiotemporal-small.pdf#page=4)

#### 6.2 三个候选的手算例子

设 A、B、C 依次到达，权重分别是 $2$、$3$、$5$。

1. **A 到达。** $S=2$。A 以 $2/2=100\%$ 的概率进入蓄水池。
2. **B 到达。** $S=5$。B 以 $3/5=60\%$ 的概率替换 A。此时 A、B 留在池里的概率分别是 $40\%$ 和 $60\%$。
3. **C 到达。** $S=10$。C 以 $5/10=50\%$ 的概率替换当前代表。其余 $50\%$ 的情况下，沿用上一步的结果。于是 A 的最终概率是 $40\%\times50\%=20\%$，B 的最终概率是 $60\%\times50\%=30\%$。

最后 A、B、C 的入选概率分别为 $2/10$、$3/10$、$5/10$。每次运行只留下一个样本，这些概率描述的是固定候选序列、多次独立运行时各样本的出现频率。

#### 6.3 为什么留存概率等于权重占比

假设处理完前 $k$ 个候选时，总权重为 $S_{\mathrm{old}}>0$，旧候选 $i$ 留在池里的概率为 $w_i/S_{\mathrm{old}}$。现在加入权重为 $w$ 的候选，得到新的总权重 $S_{\mathrm{new}}=S_{\mathrm{old}}+w$。旧候选 $i$ 在本轮结束后仍留在池里，需要它原本就在池里，并且这轮随机更新保留了旧样本。

$$
\begin{aligned}
P(\text{旧候选 }i\text{ 在更新后留下})
&=\frac{w_i}{S_{\mathrm{old}}}
   \left(1-\frac{w}{S_{\mathrm{new}}}\right)\\
&=\frac{w_i}{S_{\mathrm{old}}}\frac{S_{\mathrm{old}}}{S_{\mathrm{new}}}\\
&=\frac{w_i}{S_{\mathrm{new}}}.
\end{aligned}
$$

这次更新把所有旧候选的留存概率乘以同一个比例 $S_{\mathrm{old}}/S_{\mathrm{new}}$。新候选得到 $w/S_{\mathrm{new}}$ 的概率。第一个正权重候选已经满足这条规则，以后每次更新都保持它，所以处理完整组后，每个候选 $i$ 的入选概率就是 $w_i/\sum_j w_j$。 [ReSTIR 原论文式 (8)–(10)](https://cs.dartmouth.edu/~wjarosz/publications/bitterli20spatiotemporal-small.pdf#page=4)

#### 6.4 流式 RIS 和时空复用

流式 RIS 每生成一个候选，就计算 $w_i=\hat p(x_i)/p(x_i)$ 并立即更新蓄水池。一个像素只需保存当前样本 $Y$、累计权重 $S$ 和已处理的候选数 $M$。处理完全部候选后，若 $S>0$，用 $W=S/(M\,\hat p(Y))$ 得到最终贡献权重，并输出 $f(Y)W$。若 $S=0$，本组贡献为零。候选处理时间是 $O(M)$，为这次抽样保存的状态是 $O(1)$。原论文算法 1 写出批量 RIS，算法 2 给出蓄水池更新，算法 3 将两者接成流式 RIS。 [ReSTIR 原论文算法 1–3](https://cs.dartmouth.edu/~wjarosz/publications/bitterli20spatiotemporal-small.pdf#page=3)

蓄水池还可以合并。设两个候选组已经各自按原权重抽出了一个代表，权重和分别是 $S_A$、$S_B$。把两组视作一个更大的候选组时，可以按 $S_A:S_B$ 的比例选组，再取该组已经选好的代表。A 组内权重为 $w_i$ 的候选最终入选的概率为

$$
\underbrace{\frac{S_A}{S_A+S_B}}_{\text{选中 A 组}}\,
\underbrace{\frac{w_i}{S_A}}_{\text{候选 }i\text{ 是 A 组代表}}
=\frac{w_i}{S_A+S_B}.
$$

这个概率与把两组候选合在一起按原权重抽样一致。ReSTIR 时空复用利用了这种性质，从邻近像素或上一帧读取 reservoir。不同着色点的目标函数 $\hat p$ 会变，因此跨像素或跨帧使用样本时，还要根据当前着色点重新评估目标函数并调整权重。 [ReSTIR 原论文 §3.2](https://cs.dartmouth.edu/~wjarosz/publications/bitterli20spatiotemporal-small.pdf#page=5)

### 7. 用 reservoir 做时域和空间复用

当前像素先用流式 RIS 生成自己的初始 reservoir。**时域复用**用运动向量把当前像素重投影到上一帧，从有效的对应像素读取历史 reservoir。**空间复用**从当前帧的邻近像素读取 reservoir。每个来源都可以用一个代表样本 $Y$ 和它代表的候选组信息参与当前像素的重采样。原论文算法 5 先做时域复用，再做空间复用，最后着色。 [ReSTIR 原论文 §3.2、算法 5](https://cs.dartmouth.edu/~wjarosz/publications/bitterli20spatiotemporal-small.pdf#page=6)

#### 7.1 在当前着色点重新给样本打分

如果来源和当前像素使用同一个目标函数，直接用各组的累计权重 $S$ 合并即可。跨像素或跨帧时，法线、材质、观察方向和光源相对位置都可能变化。要把来源 reservoir 的代表样本 $Y$ 放到当前像素重新求值，并用新旧目标评分的比值调整这组样本的合并权重。

$$
w_{\mathrm{reuse}} =
S_{\mathrm{src}}\,
\frac{\hat p_{\mathrm{cur}}(Y)}{\hat p_{\mathrm{src}}(Y)}
$$

例如，邻居的权重和 $S_{\mathrm{src}}=100$，它的代表样本在邻居处得分为 $4$，到当前像素得分为 $1$，这个邻居就以 $100\times1/4=25$ 的权重参与合并。当前像素自己的初始 reservoir 已经按 $\hat p_{\mathrm{cur}}$ 生成，所以它的评分比值为 $1$，直接用自己的 $S$。 [ReSTIR 原论文 §3.2](https://cs.dartmouth.edu/~wjarosz/publications/bitterli20spatiotemporal-small.pdf#page=5)

#### 7.2 从保存的 Y、M、W 计算合并权重

原论文跨像素或跨帧保存的是代表样本 $Y$、它代表的候选数 $M$，以及最终贡献权重 $W$。由流式 RIS 的定义 $W_{\mathrm{src}}=S_{\mathrm{src}}/(M_{\mathrm{src}}\hat p_{\mathrm{src}}(Y))$，合并时可以直接写成

$$
w_{\mathrm{reuse}}=\hat p_{\mathrm{cur}}(Y)\,W_{\mathrm{src}}\,M_{\mathrm{src}}.
$$

每个输入 reservoir 给新一轮抽样提供一个代表样本。使用加权蓄水池更新规则，按各自的合并权重抽出新的代表 $Y_{\mathrm{out}}$，并累计所有合并权重 $S_{\mathrm{out}}$。候选数 $M_{\mathrm{out}}$ 则累加各个输入 reservoir 所代表的有效候选数。例如两个代表分别对应 $32$ 和 $64$ 个候选，合并后代表 $96$ 个候选。

原论文算法 4 的基本合并用 $W_{\mathrm{out}}=S_{\mathrm{out}}/(M_{\mathrm{out}}\hat p_{\mathrm{cur}}(Y_{\mathrm{out}}))$ 得到输出权重。最终采用当前像素的着色和可见性，计算 $f_{\mathrm{cur}}(Y_{\mathrm{out}})W_{\mathrm{out}}$。论文 §4 进一步讨论跨表面复用的偏差与校正。 [ReSTIR 原论文算法 4–5、§4](https://cs.dartmouth.edu/~wjarosz/publications/bitterli20spatiotemporal-small.pdf#page=6)

### 8. 一帧内的 ReSTIR DI 流程

ReSTIR DI 分为初始 RIS、时域复用、空间复用和最终着色四个阶段。最终着色查询当前帧可见性。RTXDI 也可以在初始 RIS 后筛除被遮挡的代表，并在 `RAY_TRACED` 模式下查询复用来源的可见性，用于偏差校正。SparkEngine 的时域接入见 [3.3 时域复用实施方案](#33-时域复用实施方案)。 [RTXDI 集成文档](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Doc/Integration.md#7-perform-light-sampling-and-resampling) · [RTXDI 偏差校正文档](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Doc/NoiseAndBias.md#spatiotemporal-reuse-bias)

```mermaid
flowchart TD
    G["当前帧表面与光源数据"] --> I["初始 RIS"]
    I --> T["时域复用"]
    H["上一帧 reservoir 和表面数据"] --> T
    MV["当前帧运动向量"] --> T
    T --> S["空间复用：读取邻居的时域结果"]
    S --> F["最终着色：查询当前像素到 Y 的可见性"]
    F --> L["直接光照 → 降噪"]
    S --> N["保存最终 reservoir，供下一帧复用"]
```

#### 8.1 初始 RIS

SparkEngine 已将 [ReGIR 候选生成](#1-regir-候选生成方案)接入[像素级初始 RIS](#2-像素级初始-ris)。

从当前像素的表面数据得到着色位置、法线、观察方向和材质。从容易抽样的光源分布生成 $M_0$ 个候选，对每个候选依次执行：

1. 记录灯光样本的身份和参数。面光源样本可以用灯的身份和灯面上的采样坐标表示。
2. 得到生成该样本的源 PDF $p(x_i)$。例如，选灯概率乘以给定该灯的面上采样密度。
3. 用当前表面的未遮挡贡献计算目标评分 $\hat p_{\mathrm{cur}}(x_i)$，以 $w_i=\hat p_{\mathrm{cur}}(x_i)/p(x_i)$ 更新蓄水池。

单一源分布的初始 RIS 输出 $(Y,M,W)$，其中 $W=S/(M\hat p_{\mathrm{cur}}(Y))$，$M$ 是本轮生成的候选数。$S$ 是本轮抽样的累计权重，结束时可以折算进 $W$。整组权重为零时，输出空 reservoir。RTXDI 多来源采样的归一化和复用计数见[实现计划](#3-对齐-rtxdi-full-sample-的-restir-di)。 [ReSTIR 原论文算法 3](https://cs.dartmouth.edu/~wjarosz/publications/bitterli20spatiotemporal-small.pdf#page=5)

#### 8.2 时域复用

用运动向量把当前着色点重投影到上一帧。RTXDI 结合深度、法线、邻域查找和同屏坐标回退来选择一个历史来源。历史资源失效或查找失败时，使用本帧初始 reservoir。历史样本通过灯光身份映射和采样坐标在当前帧重建。 [RTXDI 时域查找](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/TemporalResampling.hlsli#L50-L154)

将当前像素的初始 reservoir 和通过检查的历史 reservoir 一起送入合并。对来源 $r$，使用当前表面的评分和来源的归一化权重：

$$
w_{\mathrm{merge}}(r)
=\hat p_{\mathrm{cur}}(Y_r)\,W_r\,M_r^{\mathrm{eff}}.
$$

$M_r^{\mathrm{eff}}$ 是本轮允许该来源代表的有效候选数，时域历史的上限通过它限制旧样本的影响。抽出代表后，RTXDI 再根据该样本在各来源表面的评分完成归一化。具体公式和两次评分的区别见 [3.3.3 蓄水池合并与归一化](#333-蓄水池合并与归一化)。 [ReSTIR 原论文算法 4](https://cs.dartmouth.edu/~wjarosz/publications/bitterli20spatiotemporal-small.pdf#page=6) · [RTXDI 时域归一化](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/TemporalResampling.hlsli#L177-L208)

#### 8.3 空间复用

从当前帧中心像素周围挑选邻居，结合深度、法线等条件筛选几何上相近的表面。取中心和这些邻居的时域 reservoir，在中心表面给每个代表样本重新打分，再执行相同的合并规则。

同一轮空间复用统一读取时域阶段已经写完的结果，并写到本轮的空间输出。如果进行第二轮空间复用，它读取第一轮空间复用的完整结果。这样每个像素看到的邻居数据都来自同一个阶段。 [ReSTIR 原论文算法 5](https://cs.dartmouth.edu/~wjarosz/publications/bitterli20spatiotemporal-small.pdf#page=6) · [RTXDI 空间复用](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Doc/ShaderAPI.md#rtxdi_dispatialresampling)

时域和空间合并都分成两个动作。**选择代表之前**，把各来源的代表 $Y_r$ 放到当前表面求值，用合并权重抽出本轮的 $Y$。**确定代表之后**，采用 `BASIC` 时，将同一个最终样本 $Y$ 放回各参与合并的来源表面求目标评分，用这些评分归一化本轮的输出权重 $W$。输出还包括新的 $Y$ 和累计的有效候选数 $M$，供下一轮继续合并。 [RTXDI 偏差校正文档](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Doc/NoiseAndBias.md#spatiotemporal-reuse-bias)

#### 8.4 最终着色和历史

在当前帧重建最终 reservoir 的灯光样本 $Y$，从当前着色点向它查询可见性。再用当前表面的材质、几何和发光数据得到 RGB 贡献，并乘最终权重：

$$
L_{\mathrm{direct}}
=V_{\mathrm{cur}}(Y)\,F_{\mathrm{cur,unoccluded}}(Y)\,W_{\mathrm{final}}.
$$

公式里的 $F_{\mathrm{cur,unoccluded}}$ 和 $W_{\mathrm{final}}$ 使用同一测度。按 RTXDI 的灯采样坐标口径保存权重时，立体角口径的 RGB 贡献还要除以灯内条件 PDF。被遮挡时 $V_{\mathrm{cur}}(Y)=0$，本次直接光贡献为零。SparkEngine 的 RELAX 漫反射和镜面通道共用同一个距离。可见时取到灯的距离，遮挡时取到遮挡物的距离，没有有效样本时为零。最终 reservoir 留给下一帧的时域复用。 [SparkEngine 距离写入](../Engine/Asset/Shaders/Lighting/DirectLighting.hlsl#L92-L110) · [RTXDI 着色乘数](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/ShadingHelpers.hlsli#L63-L92)

#### 8.5 分阶段验证

1. **只启用初始 RIS。** 检查正式采样路径的源 PDF、目标评分和最终权重。观察方向光、ReGIR 格内外和低粗糙度表面的直接光与镜面 `HitDistance`。
2. **加入时域复用。** 检查相机移动、表面刚显露和灯光变化时的历史选取与回退。
3. **加入空间复用。** 在墙角、阴影边界和几何交界处检查稳定的亮度偏差，同时观察噪声与 GPU 耗时，再评估降噪后的结果。

## 实现

### 1. ReGIR 候选生成方案

ReGIR 接替临时的 `LightWeightTree` 候选生成路径，采用 RTXDI 的 `Onion` 布局。ReGIR 按格子内的预期贡献重采样，让不同位置的着色点从各自的候选分布抽灯。实现与验证使用同一个固定版本的 RTXDI，分别对照层组生成、格子查询、体积评分、填槽和格外回退。 [RTXDI ReGIR 集成说明](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Doc/Integration.md#world-space-sampling-and-regir)

帧内顺序为 `SceneLights 更新 → 准备局部灯和方向光列表 → ReGIR 填槽 → 像素级初始 RIS 与直接光着色`。格子划分和单样本直接光已分别验证，当前管线已接入时域复用，后续阶段见 [3.4](#34-后续实施顺序)。 [SparkEngine 帧管线](../Engine/Code/RunTime/Feature/Render/RenderSystem.cpp#L264)

#### 1.1 第一笔提交验证 Onion 格子划分

`ReGIRSystem` 放在 `Engine/Code/RunTime/Feature/Render/ReGIR/`，与 `Render/Geometry/`、`Render/Material/` 同层。`RenderSystem` 持有它并驱动生命周期。`Init()` 生成 Onion 布局并创建上传缓冲。`Update()` 在主视图更新后读取相机世界位置，将当帧参数写入自己管理的 `StagingBuffer`，并用 `ReGIRParameterBufferTag` 标记当帧缓冲。 [现有渲染系统更新顺序](../Engine/Code/RunTime/Feature/Render/RenderSystem.cpp#L434)

`SceneBindingSystem` 每帧按 Tag 找到当帧缓冲，为它登记 `ShaderBufferUsage`，指定只读结构化视图、Scene 共享组和输入名。`g_ReGIRParams : register(t8, space0)` 在 `SceneBindings.hlsli` 和 `SharedGroupLayouts` 中同步声明。调试视图和后续建表 pass 通过 `ImportShared`、`ReadBuffer` 声明读取，Render Graph 根据资源的 `ShaderBufferUsage` 完成绑定。 [Scene 共享组布局](../Engine/Code/RunTime/Feature/Render/Binding/SharedGroupLayouts.cpp#L29) · [Render Graph 解析共享缓冲](../Engine/Code/RunTime/Feature/Render/RenderGraph/RenderGraphCompiler.cpp#L1262)

以主相机的世界位置为中心。最内侧是一个球形格子，外部同心球壳再按仰角和方位角切分。近处的格子小，外层的格子大。CPU 按 RTXDI 生成层组、纬度环、各层偏移和格子总数，随帧上传中心和尺度。GPU 提供两项查询。

- **世界位置 → 格子索引。** 用到中心的距离、仰角和方位角定位球壳、纬度环和格子。覆盖范围外返回无效索引。
- **格子索引 → 代表体积。** 输出格子的中心和代表半径，后续填槽用这个体积给灯打分。

用 G-buffer 中的表面位置查格，按格子 ID 上色。先固定相机、关闭查格抖动，核对中心格、南北半球、方位角接缝、壳层边界和覆盖范围外，并检查格子中心反查得到的索引。无灯场景即可验收。填槽阶段再配套启用 RTXDI 的查格抖动和评分半径扩张。 [RTXDI CPU 布局生成](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Source/ReGIR.cpp#L62-L115) · [RTXDI Onion 双向查询](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/ReGIR/ReGIRSampling.hlsli#L54-L193)

#### 1.2 用解析局部灯填充采样槽

从 `SceneLights` 准备一份紧凑的有效灯槽列表，首批覆盖点光、聚光和矩形灯。均匀选灯按有效条目数计算概率。方向光使用独立来源。体积评分参考 RTXDI Full Sample，点光用体积平均距离估计衰减，聚光加光锥相交检查，矩形灯用近似立体角并检查发光面朝向。只有整个接收体积都超出 SparkEngine 的 `range` 时，才因范围限制将评分置零。正式计算贡献时，仍按当前着色点求值。 [现有灯槽定义](../Engine/Code/RunTime/Feature/Render/Binding/Scene/SceneBinding.h#L48) · [SparkEngine 范围衰减](../Engine/Asset/Shaders/Lib/LightRadiance.hlsli#L19) · [RTXDI 点光体积评分](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/PolymorphicLight.hlsli#L235-L248) · [RTXDI 矩形灯体积评分](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/PolymorphicLight.hlsli#L499-L511)

每个格子分配固定数量的采样槽。每个 compute 线程为一个槽从局部灯源分布 $q$ 抽 $M$ 次，按体积目标评分 $\hat p_{\mathrm{cell}}(l)$ 做一轮流式 RIS。槽写入获选灯槽 $Y$ 和归一化权重 $W$。

$$
S=\sum_{i=1}^{M}\frac{\hat p_{\mathrm{cell}}(l_i)}{q(l_i)},
\qquad
W=\frac{S}{M\,\hat p_{\mathrm{cell}}(Y)}.
$$

整组权重为零时写空槽。先用 RTXDI 的 `Uniform` 模式核对权重，再接 `Power_RIS`。`Power_RIS` 复用现有的逐灯功率估算，构建局部灯预采样分布。每个预采样条目保存实际选灯概率或其倒数。Render Graph 声明建表写入和着色读取，当帧消费者使用当帧的灯槽数据。 [RTXDI 填槽与权重](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/LightSampling/PresamplingFunctions.hlsli#L150-L226) · [现有解析灯功率估算](../Engine/Asset/Shaders/Lighting/LightWeightTree.hlsl#L23)

#### 1.3 用单样本直接光验收

单样本版本已接入 `DirectLightingPass`（`c719e0d2`）。按灯数比例选择局部灯或方向光。选中局部灯时，从世界位置查格，等概率抽一个槽，几何灯在槽指定的三角形上均匀采点。设选中局部灯池的概率为 $P_{\mathrm{local}}$，灯内条件 PDF 为 $p_{\mathrm{shape}}$，槽权重为 $W_{\mathrm{cell}}$，则格内局部光路径的估计量为 $W_{\mathrm{cell}}f/(P_{\mathrm{local}}p_{\mathrm{shape}})$，其中 $f$ 是使用相同测度的、包含可见性的当前表面 RGB 贡献。格内抽到空槽时贡献为零。方向光和格外局部灯沿用均匀选灯。 [SparkEngine 直接光采样](../Engine/Asset/Shaders/Lighting/DirectLighting.hlsl#L32) · [RTXDI 查格、取槽与格外回退](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/InitialSampling.hlsli#L136-L264)

| 场景 | 检查项 |
| --- | --- |
| 单个解析灯、两盏不同功率的解析灯 | 单灯在体积评分为正时选灯权重为 1。两灯用固定候选与随机数核对入选结果和 $W$。 |
| 只靠发光网格照明的表面 | 用至少两个面积不同的三角形，核对槽里的三角形索引和灯内 PDF，并与同一组网格的高样本数均匀采样比较。 |
| 多房间、局部密集灯 | 固定相机和灯集合，用同一局部灯池的高样本数均匀采样作为直接光参考，在降噪、TAA 和色调映射前核对线性 HDR 累积均值。另用相同着色样本预算比较有贡献候选的比例与噪声，并记录建表 GPU 耗时。 |
| 相机跨格或跨覆盖边界，灯移动或删除 | 检查格子切换、格外回退、空槽和灯槽有效性，观察有无持续的亮度跳变。 |

#### 1.4 接入静态发光网格

解析灯的填槽结果验收后，将静态发光网格纳入同一份活跃局部灯列表。每个活跃发光网格占一项，存原始 `SceneLights` 槽位 ID。填槽时先抽灯槽，抽到发光网格再从它的 `TriangleCount` 个三角形中均匀抽一个。列表大小随发光网格数增长，体积评分仍以三角形为单位。 [SparkEngine 发光网格登记](../Engine/Code/RunTime/Feature/Render/Binding/Scene/SceneBindingSystem.cpp#L319) · [RTXDI 三角形体积评分](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/PolymorphicLight.hlsli#L625-L637)

设活跃局部灯列表有 $N$ 项，抽中的网格有 $T_l$ 个三角形。均匀模式下，解析灯的候选概率为 $q(l)=1/N$，网格三角形的候选概率为 $q(l,t)=1/(N T_l)$。填槽按这个联合概率计算 RIS 权重，获选样本保存原始灯槽 ID、`PrimitiveIndex` 和 $W$。覆盖范围外的均匀回退沿用同一套两级选样，直接用实际联合概率给样本加权。

建表复用发光灯槽中的 `GeometryData` 和实例变换。通过现有索引寻址只取三个顶点位置，计算世界空间重心和面积，用近似立体角乘发光亮度作为体积评分。沿用现有发光网格的双面发光规则。第一版以材质的发光颜色和强度估计评分，发光纹理在正式着色时按采样点的 UV 求值。 [几何读取](../Engine/Asset/Shaders/Lib/Geometry/MeshGeometry.hlsli#L47) · [世界空间三角形](../Engine/Asset/Shaders/Lib/Geometry/GeometrySurface.hlsli#L19) · [最终发光求值](../Engine/Asset/Shaders/Lib/Sample/LightSampling.hlsli#L307)

读取 ReGIR 槽时，在 `PrimitiveIndex` 指定的三角形上均匀抽一点。此时面积条件 PDF 为 $1/A_t$，其中 $A_t$ 是该三角形的世界空间面积。现有网格采样会在着色阶段抽三角形，因此其 PDF 还含有 $1/T_l$。在 ReGIR 路径中，这个因子已经计入建表的 $q(l,t)$。 [现有网格采样 PDF](../Engine/Asset/Shaders/Lib/Sample/LightSampling.hlsli#L302)

按已验收抓帧的 2,229 格、每格 64 槽、每槽 8 个候选计算，一帧约有 114 万次候选评分。若几何灯占候选的三分之一，按每个候选读取三个 32 位索引和三个顶点位置估算，几何读取的有效载荷约为每帧 18.3 MB。实际显存流量受缓存命中和访问分布影响，以建表 pass 的 GPU 耗时判断是否值得增加缓存。如果重复读取和变换成为瓶颈，再缓存逐三角形的世界空间重心、面积和平均发光亮度，供后续候选评分复用。每次建表仍重新抽候选，实际着色仍在获选三角形上抽点。 [当前建表预算](../Engine/Code/RunTime/Feature/Render/Feature/Lighting/ReGIRBuildPass.cpp#L16)

### 2. 像素级初始 RIS

`ReSTIRDISamplingPass` 使用 `SampleReSTIRDI()`，为每个像素分别分配 8 次局部选灯、1 次方向光选灯和 1 次全局 BRDF 射线采样。格内局部灯从 ReGIR 槽取样，格外均匀选局部灯。方向光从独立灯池取样。BRDF 射线命中发光网格时生成灯光候选。空槽、采样失败和零贡献都以零权重计入各自的采样预算。 [候选预算](../Engine/Asset/Shaders/Lib/Sample/ReSTIRDISampling.hlsli#L12) · [采样入口](../Engine/Asset/Shaders/Lib/Sample/ReSTIRDISampling.hlsli#L244)

每个有效候选用当前表面的漫反射与镜面 BRDF 乘入射辐亮度，再取亮度作为未遮挡评分 $t_i$。候选权重还乘以对应来源的采样校正、MIS 权重和候选数的倒数。局部灯与 BRDF 对发光网格使用平衡启发式，参考灯光 PDF 为均匀局部选灯概率乘灯内 PDF。ReGIR 槽权重用于校正实际的局部灯候选。槽已经选定三角形时，代码移除灯内 PDF 中重复计入的均匀选三角形因子。 [候选来源与评分](../Engine/Asset/Shaders/Lib/Sample/ReSTIRDISampling.hlsli#L81) · [平衡启发式](../Engine/Asset/Shaders/Lib/Sample/MIS.hlsli#L6)

**默认路径（`RESTIR_DI_ANALYTIC_BRDF_PER_LIGHT=0`）。** 全局 BRDF 方向同时用于发光网格的 TLAS 查询和[解析灯遍历](../Engine/Asset/Shaders/Lib/Sample/ReSTIRDISampling.hlsli#L205)。遍历活跃局部灯和方向光列表，对矩形灯和有限角度方向光[反解采样坐标](../Engine/Asset/Shaders/Lib/Sample/LightSampling.hlsli#L232)。解析灯互不遮挡，同方向的所有命中分别进入蓄水池。点光源、聚光灯和零角度方向光只走直接选灯。后续可用 Light BVH 加速局部灯遍历。

两侧 MIS 使用相同的参考密度。设灯池大小为 $K$，选灯次数为 $N$，灯光侧密度为 $N p_{\mathrm{light}}(Y\mid l)/K$，一次全局 BRDF 采样的密度为 $p_{\mathrm{BRDF}}(Y)$。矩形灯使用整个活跃局部灯池和 8 次选灯，方向光使用独立方向光池和 1 次选灯。BRDF 侧遍历全部灯，因此命中贡献无需再乘选灯权重。

**参考路径（`RESTIR_DI_ANALYTIC_BRDF_PER_LIGHT=1`）。** 关闭全局 BRDF 方向的解析灯遍历，保留发光网格查询。每次选中矩形灯或有限角度方向光，再用独立的 Sobol 维度组生成一个 BRDF 方向，只与选中的灯求交。局部灯最多追加 8 次，方向光最多追加 1 次。

参考路径的两个候选分别[进入同一个蓄水池](../Engine/Asset/Shaders/Lib/Sample/ReSTIRDISampling.hlsli#L150)。设选灯权重为 $W_l$，该类选灯尝试次数为 $N$，两种技术各抽一次，对每个候选方向 $Y$ 使用平衡启发式。

$$
w(Y)=\frac{W_l}{N}\frac{t(Y)}{p_{\mathrm{light}}(Y\mid l)+p_{\mathrm{BRDF}}(Y)}.
$$

两个 PDF 都按立体角计算，BRDF 密度包含漫反射与镜面分支概率。未命中时该次尝试贡献零，不重抽，也不改变另一候选的分母。解析求交只确定灯面位置，获胜后仍需检查遮挡。`sourcePdf` 只记录灯内 PDF，初始 $M$ 仍为 1。

验收时固定视角，对照矩形灯与等辐亮度发光面片在粗糙度 0.043、0.1 和粗糙表面上的镜面方差与多帧平均亮度。另测遮挡、有限角度太阳和初始 RIS 的 GPU 耗时。

初始 RIS 在立体角口径计算获选样本 $Y$ 的评分 $t_Y$ 和权重 $W_\omega=S/t_Y$，各来源的候选数已计入候选权重。写记录时按 [3.3.1 统一蓄水池字段](#331-统一蓄水池字段)换到 RTXDI 的灯采样坐标口径，已完成的初始 RIS 计为 $M=1$。着色 Pass 从记录重建灯光样本、还原立体角权重、求可见性和直接光贡献，再把可见性和命中距离写回。两个 RELAX 通道使用同一个距离。 [像素权重归一化](../Engine/Asset/Shaders/Lib/Sample/ReSTIRDISampling.hlsli#L364) · [记录写入与样本重建](../Engine/Asset/Shaders/Lighting/DirectLightingCommon.hlsli#L36)

### 3. 对齐 RTXDI Full Sample 的 ReSTIR DI

SparkEngine 的目标流程为 `ReGIR → 多来源初始 RIS → 时域复用 → 空间复用 → 最终样本着色 → RELAX`。当前已接入初始可见性筛选和时域复用。接下来的六项工作见 [3.4 后续实施顺序](#34-后续实施顺序)。 [RTXDI 帧流程](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Doc/Integration.md#frame-rendering-sequence)

1. **按来源采样、初始 MIS 和单样本直接光着色。** 在 `Lib/Sample` 的初始采样实现中定义各来源的候选数，起步采用 8 个局部灯、1 个方向光和 1 次 BRDF 采样。`Lighting/ReSTIRDISampling.hlsl` 使用已有的灯列表和 ReGIR 绑定调用该入口，并把结果写成逐像素记录。格内局部灯从 ReGIR 取样，格外沿用均匀回退，方向光从独立灯池取样。用现有 BRDF 射线命中重建接口生成灯样本。连续候选在立体角测度下做初始 MIS，ReGIR 候选使用槽的重采样权重，BRDF 命中侧按光源身份求局部灯源 PDF。各来源合并成一个初始 reservoir，由获胜样本计算漫反射、镜面反射和可见性。旧 GGX 直接光叠加随这次改动移除。环境光候选在接入可采样的环境辐亮度和对应分布后加入。 [RTXDI 初始 MIS 和合并](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/InitialSampling.hlsli) · [RTXDI 光源 PDF 查询](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/RtxdiApplicationBridge/RAB_LightSampling.hlsli)
2. **让逐像素 reservoir 成为 GPU 资源。** 保存可重建的样本引用 $Y$、归一化权重 $W$ 和复用计数 $M$。初始候选预算用于初始 MIS 和归一化。RTXDI 合并各来源并完成初始归一化后，将输出的复用计数 $M$ 设为 1。先验证写出 reservoir 再读回着色与上一阶段一致，并检查 RELAX 两个通道的 `HitDistance` 是否与获胜样本的可见性查询一致。 [RTXDI reservoir 接口](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Doc/ShaderAPI.md#rtxdi_packeddireservoir) · [NRD 输入说明](https://github.com/NVIDIA-RTX/NRD#inputs)
3. **时域复用已接入。** 已完成字段迁移、历史查找、蓄水池合并和偏差校正。`RTXDIGradientPass` 已接入实际历史来源。见 [3.3 时域复用实施方案](#33-时域复用实施方案)。
4. **接空间复用。** 用已完成的时域输出作为邻居输入，对通过深度和法线检查的邻居样本重新评分并完成归一化。空间 Pass 产出最终 reservoir，供当帧着色和下一帧复用。 [RTXDI 空间复用](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Doc/ShaderAPI.md#rtxdi_dispatialresampling)

第一步在正式采样路径上验收。检查方向光、ReGIR 格内外、BRDF 命中发光网格以及无有效候选的像素。确认漫反射和镜面直接光来自同一个获胜样本，并检查低粗糙度表面的 RELAX 镜面 `HitDistance`。 [分阶段验证](#85-分阶段验证)

#### 3.1 RTXDI Full Sample 的历史置信度

Full Sample 用参与最终着色的像素蓄水池作为复测来源。梯度衡量同一个光源样本在两帧之间的可见性或光照变化。实现需要保留前后两帧的最终蓄水池及其着色亮度，还要记录时域复用找到的历史像素。 [RTXDI 置信度说明](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Doc/Confidence.md#temporal-gradients-in-rtxdi)

1. **随最终着色保存蓄水池和亮度。** `ShadeSamples.hlsl` 从最终蓄水池重建光源样本，求可见性，并用蓄水池权重和灯内 PDF 着色。`RestirLuminance` 分别记录还原漫反射材质因子后的亮度和镜面去调制前的亮度。Full Sample 将 `reservoir.age > 0` 的记录置零，避免使用复用可见性得到的亮度作为梯度参考。 [最终着色和亮度记录](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/DI/ShadeSamples.hlsl) · [着色权重](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/ShadingHelpers.hlsli)
2. **保留时域复用的来源坐标。** 时域复用写出 `temporalSamplePixelPos`。普通历史匹配找到符合条件的来源时记录上一帧坐标，缺少有效来源时使用无效坐标。坐标在蓄水池合并前确定，所以也能用于复测最终选中了当前帧样本的像素。梯度 Pass 按这个坐标读取上一帧的着色亮度和蓄水池。 [RTXDI 时域复用](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/TemporalResampling.hlsli#L118-L174) · [梯度的历史来源](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/DenoisingPasses/ComputeGradients.hlsl#L43-L95)
3. **每块选一个样本，用另一帧的场景复测。** 在块内比较两帧缓存的漫反射和镜面亮度，选两者最大值最高的样本。取它的光源 ID、灯面采样坐标和蓄水池权重，映射到另一帧的光源记录。保留来源帧的表面材质，按接收点运动重建另一帧的位置，用对应帧的 BVH 重新查可见性。两次求值使用同一个蓄水池权重，复测禁用最终可见性复用。光源无法映射时，参考帧的亮度就是变化量。 [跨帧梯度复测](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/DenoisingPasses/ComputeGradients.hlsl#L83-L150)
4. **滤波后生成两路历史置信度。** 每个分量分别保存亮度差 $G=|L_{\mathrm{src}}-L_{\mathrm{other}}|$ 和参考亮度 $R=\max(L_{\mathrm{src}},L_{\mathrm{other}})$。先对 $G$ 和 $R$ 做 A-trous 空间滤波，再上采样，通过 $\operatorname{saturate}(1-G/(R+\mathrm{darknessBias}))$ 和敏感度指数转为置信度。置信度自身有一段短时域历史，输出漫反射和镜面两张纹理供 NRD 使用。RTXDI 也建议在时域复用中使用光线追踪偏差校正，以改善动态阴影区域的梯度质量。 [梯度空间滤波](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/DenoisingPasses/FilterGradientsPass.hlsl) · [置信度转换与时域滤波](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/DenoisingPasses/ConfidencePass.hlsl) · [动态阴影中的偏差校正](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Doc/Confidence.md#converting-the-gradients-into-confidence)

SparkEngine 先验证蓄水池写出和读回着色，再让梯度 Pass 用同一份蓄水池在两帧重建并着色，具体见[样本历史输出的迁移](#样本历史输出的迁移)。用固定相机下的移动遮挡物对照原始梯度、两路置信度和 RELAX 时间累积输出，确认刚露出的地板能否触发历史降权。 [现有梯度选点](../Engine/Asset/Shaders/Lighting/LightHistoryGradient.hlsl#L326) · [现有置信度输入](../Engine/Asset/Shaders/Lighting/NRDInput.hlsl#L48)

#### 3.2 逐像素蓄水池的存储方案

逐像素蓄水池存进**两张按像素对齐的图像**，每个像素一条 32 字节的逻辑记录。当前由初始采样写入 `Initial`，时域 Pass 写入 `Temporal`，空间 Pass 写入 `Final`，`DirectLightingPass` 按同一像素坐标读回并着色，再把可见性和命中距离写回。评分和权重的换算见 [3.3.1](#331-统一蓄水池字段)。

| 资源 | 格式 | 字段 |
| --- | --- | --- |
| `ReservoirFinalSample` | `R32G32B32A32_UINT`（16 B） | `lightData`、`primitiveIndex`、`uvData`、`M` |
| `ReservoirFinalWeights` | `R32G32B32A32_UINT`（16 B） | `targetPdf`、`weight`、`packedSourcePdfAndVisibility`、`hitT` |

| 字段 | 通道 | 含义 |
| --- | --- | --- |
| `lightData` | Sample.x | bit 31 标记有效，bit 30 标记由 BRDF 提议生成，其余位保存原始 `SceneLights` 槽号 |
| `primitiveIndex` | Sample.y | 获选发光三角形的索引，解析灯写 0 |
| `uvData` | Sample.z | 两个 16 位 UNORM 采样坐标，几何灯存重心坐标，解析灯沿用现有坐标约定 |
| `M` | Sample.w | 浮点置信权重，以 `asuint(M)` 存储并用 `asfloat` 读取。初始 RIS 写 1，未采样写 0，时域复用保留小数部分 |
| `targetPdf` | Weights.x | 灯采样坐标口径的目标评分 $q$ |
| `weight` | Weights.y | 灯采样坐标口径的归一化权重 $W$ |
| `packedSourcePdfAndVisibility` | Weights.z | bit 0 是当前接收点的可见性证明，最终着色后保存实测结果，bits 31–1 保存来源样本的灯内 PDF |
| `hitT` | Weights.w | 可见时到获选灯的距离，遮挡时到最近遮挡物的距离，即 RELAX 的距离引导 |

样本身份由 `lightData != 0` 判断。已采样的零权重记录可携带 `M`，未采样的像素写全零。所有有效代表都使用灯采样坐标测度。来源 PDF 无效或换算后评分、权重无法表示为有限正数时，清空代表并保留 `M`。`targetPdf` 描述样本在写入像素上的评分，跨表面复用时在目标表面重新求值。 [SparkEngine 打包和读取](../Engine/Asset/Shaders/Lib/Sample/ReSTIRDIReservoir.hlsli) · [RTXDI 打包记录](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/ReservoirStorage.hlsli)

可见性和命中距离由着色 Pass 写回，权重图中的来源 PDF 与采样阶段写入的评分和权重随原记录写回。两个写入者共用一个记录，因此着色 Pass 把权重图绑定成 UAV 做读改写。 [可见性写入](../Engine/Asset/Shaders/Lighting/DirectLighting.hlsl#L92-L98)

**为什么是图像而不是 `StructuredBuffer`。** 一张纹理格式最多四个 32 位分量，即 16 字节，所以这条记录至少两张图；`elementSize` 任意是 `StructuredBuffer` 在容器这一维唯一的原生优势。而历史恰好是渲染图已经做掉的事：`ReadPreviousImage` 在缺失上一帧时给 stand-in 并把 `BindValid` 置 0，上一帧描述符与本帧不一致（改分辨率）时自动作废旧历史，生产者本帧缺席时直接断言。RTXDI 选 buffer 是因为它是库，只能用"一个 buffer 加三个 array 索引"自描述 pass 链和上一帧，资源还要应用侧创建；我们用名字表达同样的东西。性能维度两者打平：整屏写和同像素读在两种容器上都是合并的 16 字节访问，邻居读在图像上拿到硬件 swizzle，buffer 要手写 16×16 块线性才能对齐。两张图分开还让梯度先用权重图选出探针、只在求值那一步读样本图。代价是每个 pass 多一个绑定，以及时域和空间落地后中间 array 会占渲染图的瞬态预算。 [上一帧读取的实现](../Engine/Code/RunTime/Feature/Render/RenderGraph/RenderGraphBuilder.cpp#L1425-L1474) · [RTXDI 历史数组轮换](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Source/ReSTIRDI.cpp)

实现约束：

1. 初始采样 pass 每帧无条件创建两张图像并每帧 dispatch，`lightingReady` 只在 shader 内决定写有效记录还是空记录：读上一帧的 pass 只有在生产者本帧存在时才能声明读取。
2. 每个视图内像素都要写。天空、非 `SHADINGMODELID_DEFAULT_LIT` 和未采样时写全零。已采样但没有获胜样本时写 `M=1`，其余字段写零。
3. 索引按绝对像素，Sobol 种子仍取像素坐标减去视图矩形起点。
4. `packedSourcePdfAndVisibility` 的 bit 0 保存可见性，高 31 位保存来源 PDF 的无符号位表示。接可见性复用时再确定帧龄和屏幕偏差的存储位置。
5. 着色 pass 的前置条件比采样窄：它只需要灯记录、TLAS 和网格几何，因为采样 gate 失败时写的是空记录，读回后自然不着色。两个 pass 的 ready 不必同步。
6. 删掉 shader 里的一段代码后，pass 里对应的读取声明要一起删：渲染图按反射后的 layout 校验 space，未使用资源会被 DXC 从反射里剔除。只消费记录一部分的 pass 也只声明那一张图；梯度在选点阶段只读权重图，接上探针求值后才连样本图一起读。

| 阶段 | 写入 | 读取 |
| --- | --- | --- |
| 初始与时域 | 初始采样写 `ReservoirInitial`，时域 Pass 写 `ReservoirTemporal` 和 `TemporalSamplePositions` | 时域读当帧 `Initial` 和上一帧 `Final` |
| 空间与着色 | 空间 Pass 写 `ReservoirFinal`，最终着色写回可见性与距离 | 空间读当帧 `Temporal`，着色和梯度读当帧 `Final` |
| RTXDI 梯度 | 时域 Pass 写出当帧坐标图 | `RTXDIGradientPass` 按 `TemporalSamplePositions` 读取上一帧 `Final` |

每个蓄水池是 Sample 和 Weights 两张图；上一帧只对最终蓄水池声明读取。

着色时用样本引用和当帧灯记录重建 `LightSample`，从 G-buffer 重算 BRDF。初始代表在当前表面通过筛选后可免去重复查询。跨帧或跨像素替换代表时，必须清除原接收点的可见性证明并重新测量。可见时记录灯距，遮挡时记录到遮挡物的距离，空记录的 `hitT` 为 0。 [样本重建](../Engine/Asset/Shaders/Lib/Sample/LightSampling.hlsli#L302) · [直接光着色](../Engine/Asset/Shaders/Lib/RayTracing/RayTracingDirectLighting.hlsli#L13-L70) · [RTXDI 最终距离](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/ShadingHelpers.hlsli)

##### 样本历史输出的迁移

三个历史输入已经全部由记录取代，`SampleIdentity` 和 `SampleData` 已删除：

| 原输出 | 现在来自 |
| --- | --- |
| `SampleIdentity.xy` | 最终蓄水池的 `lightData` 和 `primitiveIndex` |
| `SampleData.xy` | 最终蓄水池解码后的 `uvData` |
| `SampleData.zw` | 用记录在来源帧与另一帧各求一次 BRDF：来源帧乘记录里的可见性，另一帧现场查可见性 |

`LightHistoryGradientPass` 读取前后两帧的最终蓄水池：当前帧读当帧图像，上一帧读同一名字的 `ReadPreviousImage`，上一帧缺失时 `BindValid` 给出无效标记，整块写出零梯度。每个 2×2 块从有有效表面配对的记录中选出一个探针，选点分数取 $\Delta^2 / (\max(V\hat p_{\mathrm{cur}}, V\hat p_{\mathrm{prev}}) + 0.01)$，其中 $\Delta$ 是两帧 $V\hat p$ 之差、$V\hat p$ 由记录的可见性位乘目标评分得到：这个分数等于"相对变化乘绝对变化"，刚被遮挡或刚被照亮的暗像素会赢过块内只是采样抖动的高光；没有上一帧记录时退化为纯亮度。表面配对沿用 G-buffer 重投影，接入时域复用后再使用它记录的历史来源坐标。

探针本身就是记录里的样本引用：用槽、三角形和坐标在**来源帧**与**另一帧**各重建一次同一个灯面采样点，两帧都用来源帧的材质和观察方向求 BRDF（所以材质变化不会被读成光照变化）。来源帧的可见性直接取记录里的那一位，另一帧按接收点运动重建位置、用该帧 TLAS 现场求一次可见性。两路各取漫反射与镜面的**可见入射亮度**——不含 $W$、MIS 权重和采样概率密度，也不除灯内 PDF——差值作为梯度、较大者作为参考亮度。因此每个探针只打一条阴影射线，而且发光网格样本现在也能进入梯度（此前只支持解析灯）。 [直接光贡献计算](../Engine/Asset/Shaders/Lib/RayTracing/RayTracingDirectLighting.hlsli#L55) · [梯度求值](../Engine/Asset/Shaders/Lighting/LightHistoryGradient.hlsl#L140)

这条梯度链用记录里的可见性替代样本亮度缓存。蓄水池图像由渲染图持有，梯度 Pass 用 `ReadPreviousImage` 取上一帧。首帧和分辨率变化通过 `BindValid` 和描述符比较识别，生产者与上一帧读取方须在同一帧声明资源。`SampleIdentity` 和 `SampleData` 已随这次迁移删除。当前着色 Pass 输出五路 RELAX 信号，以及参考梯度链使用的 `RestirLuminance`。 [当前历史读取](../Engine/Code/RunTime/Feature/Render/Feature/Lighting/LightHistoryGradientPass.cpp) · [着色输出](../Engine/Asset/Shaders/Lighting/DirectLighting.hlsl#L40-L48)

每块只重算获选探针，每个探针一条阴影射线。2×2 和 3×3 分块的探针数分别约为像素数的 1/4 和 1/9，即每像素约 0.25 条和 0.11 条探针阴影射线；无效探针和不需要求值的样本可提前跳过，发光网格的额外原始方向检查另计。

##### 参考实现：RTXDI 的梯度链

为了给上面的选点和口径一个可对照的基准，另有一条**完全独立**的 RTXDI 实现，不共享任何代码、不加分支、不改动蓄水池链：

1. `DirectLightingPass` 多写一个 `R16G16_FLOAT` 输出（`RestirLuminance`），内容与 RTXDI 的 `u_RestirLuminance` 同义：着色样本的漫反射/镜面亮度，在 MRT 解调之前取。
2. `RTXDIGradientPass` 每 3×3 像素选择一个探针（`kGradFactor = 3`）。在有效配对中选取两帧缓存亮度最高的样本，沿用参考帧材质在另一帧复测。跨帧灯光映射失败时使用完整参考亮度作为梯度。比较前用 `f16tof32(f32tof16(...))` 对齐缓存精度。
3. `RTXDIGradientFilterPass`：2 遍 3×3 三角核 A-trous，步长 `1 << passIndex`，两张图 ping-pong。
4. `RTXDIConfidencePass`：照 `ConfidencePass.hlsl`——`zw += darknessBias`、`saturate(1 − G/R)`、`^sensitivity`，再把置信度在 `power = 0.25` 的非线性空间里按 `blendFactor` 与上一帧混合。
5. `NRDInput` 通过 `useReferenceConfidence` 常量二选一：为真时转发参考链的结果（`Confidence` 调试视图显示的就是它），否则仍用蓄水池链自己算的那份。

与 RTXDI 的差异只有下面这些，都是引擎侧替代，不影响算法：

| 项目 | RTXDI | 这里 |
| --- | --- | --- |
| 上一帧像素 | 时域 Pass 写的 `TemporalSamplePositions` | 读取同名坐标图，见 [3.4.6](#346-梯度历史来源) |
| 亮度权重 | `CalcLuminance`（系数未能从源码确认） | `LuminanceRec709` |
| 梯度存储 | `min(gradient * GRAD_STORAGE_SCALE, GRAD_MAX_VALUE)` | 不缩放不钳制（目标图是 FP32） |
| 亮度缓存 | 可见性复用的像素（`age > 0`）写 0 | 不清零，因为没有可见性复用 |
| 滤波遍数 | 样本里的遍数未确认 | 2 |
| 着色 | `ShadeSurfaceWithLightSample` + 多态灯 | 本引擎的 `ReconstructLightSample` + `EvaluateRayTracingBRDF` |

`Gradient` 和 `Confidence` 视图都跟随 [RTXDIGradientPass.h](../Engine/Code/RunTime/Feature/Render/Feature/Lighting/RTXDIGradientPass.h) 里的 `RTXDIGradientReference::kUseReferenceConfidence`。`Gradient` 显示所选链滤波后、转换置信度前的相对亮度变化，`Confidence` 显示 `1 − RELAX 输入的置信度`。两张图都用红色表示漫反射、绿色表示镜面。

#### 3.3 时域复用实施方案

历史查找参考 RTXDI Full Sample。保留 `maxHistoryLength=20`、`depthThreshold=0.1` 和 `normalThreshold=0.5`，按表面条件启用置换，关闭同屏坐标回退。当前默认采用 Generalized Talbot MIS。上一帧 TLAS 可用时启用 `RAY_TRACED`，否则采用 `BASIC`。 [RTXDI 默认参数](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Source/ReSTIRDI.cpp#L47-L65) · [Full Sample 时域 Pass](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/DI/TemporalResampling.hlsl)

##### 3.3.1 统一蓄水池字段

沿用两张 `R32G32B32A32_UINT` 图像，写入的 `targetPdf` 和 `weight` 使用灯采样坐标的测度。记 $t_s(Y)$ 为样本在表面 $s$ 的未遮挡贡献亮度，$d_s(Y)$ 为 `LightSample.Pdf`。对扩展光源，$d_s$ 是给定该灯的立体角条件密度。delta 灯沿用离散质量 $1$。时域重算评分时沿用初始 RIS 的 BRDF、几何法线判定和发光求值，按下式定义目标评分。

$$
q_s(Y)=\frac{t_s(Y)}{d_s(Y)}.
$$

| 字段 | 时域接入后的语义 |
| --- | --- |
| `targetPdf` | 获胜样本在写入表面上的 $q_s(Y)$ |
| `weight` | 灯采样坐标口径的归一化权重 $W$ |
| `M` | 以一份初始 RIS 估计为单位的浮点置信权重 |
| `lightData`、`primitiveIndex`、`uvData` | 选中的灯槽、三角形和采样坐标。BRDF 位表示当前着色点的命中证明 |

初始 MIS 仍按立体角计算。`MakeReservoirFromSelected` 将 $W_\omega=S/t_s(Y)$ 转为 $W=W_\omega d_s(Y)$，并记录用于评分的灯内 PDF。时域合并直接读取 $W$ 和 $M$。直接光着色与 `RTXDIGradient` 用实际求值表面重建的 PDF 计算 $W/d$，`LightHistoryGradient` 用记录中的 PDF 恢复 $t_s(Y)$ 给探针排序。 [SparkEngine 记录写入与重建](../Engine/Asset/Shaders/Lighting/DirectLightingCommon.hlsli) · [RTXDI 目标函数](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/RtxdiApplicationBridge/RAB_LightSampling.hlsli#L64-L76) · [RTXDI 着色权重](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/ShadingHelpers.hlsli#L63-L92)

样本身份和计数分别存储。有效表面完成初始 RIS 后写 `M=1`，全零权重的采样结果也计入这一份。天空、非 `DEFAULT_LIT` 或采样资源未就绪时写全零记录。 [RTXDI 初始计数](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/InitialSampling.hlsli#L585-L616)

##### 3.3.2 接入时域 Pass 和历史查找

在 `ReSTIRDISamplingPass` 和 `ReSTIRDISpatialPass` 之间注册 `ReSTIRDITemporalPass`，使用 `Lighting/ReSTIRDITemporal.hlsl` 做逐像素计算。初始采样写 `ReservoirInitialSample/Weights`，时域 Pass 读取当帧 `Initial` 和通过 `ReadPreviousImage` 绑定的上一帧 `Final`，写出当帧 `ReservoirTemporalSample/Weights`。同时输出按绝对像素索引的 `TemporalSamplePositions`，无匹配时写 `int2(-1, -1)`。首帧、分辨率变化、视图历史重置或历史资源不可用时，当帧初始记录直接进入 Boiling Filter。 [RenderSystem Pass 顺序](../Engine/Code/RunTime/Feature/Render/RenderSystem.cpp#L264-L275) · [历史图像绑定](../Engine/Code/RunTime/Feature/Render/RenderGraph/RenderGraphBuilder.cpp#L1425-L1473)

1. 用前后帧抖动之差减去 `ResolvedVelocity.xy`，转换为像素位移。关闭置换时先加随机偏移。对位移取整后再加当前整数像素坐标，避免统一的半像素位移因绝对坐标舍入而合并相邻像素。用 `ResolvedVelocity.z` 预测上一帧线性深度，并检查运动向量、视图边界和历史资源。[历史查找](../Engine/Asset/Shaders/Lib/Temporal/TemporalHistoryValidation.hlsli#L322-L400)
2. 按 RTXDI 非棋盘格路径尝试重投影位置及其附近的随机候选，普通查找共最多 9 次，取第一个通过表面有效性、深度和法线检查的像素。按 Full Sample 的表面复杂度判断启用 permutation sampling，高细节表面关闭该置换。普通查找失败且启用了 fallback 时，再尝试上一帧同屏像素，并检查视图边界和表面有效性。记录匹配方式和实际历史像素，按该像素的深度及上一帧逆矩阵重建来源表面。 [RTXDI 查找顺序](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/TemporalResampling.hlsli#L50-L113) · [Full Sample 置换控制](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/DI/TemporalResampling.hlsl#L41-L49)
3. 用 `GetLightBySlot` 检查样本引用在前后帧的对应关系，沿用同一灯槽、三角形和坐标重建移动灯上的同一个样本。删除、槽位改属其他灯、三角形拓扑改变或 delta 与连续采样域切换时，历史代表的合并权重为零。已接纳的历史表面仍可携带其 $M_h$。归一化时还要做反向映射，本帧新灯在上一帧的评分取零。 [SparkEngine 灯槽记录](../Engine/Asset/Shaders/SceneBindings.hlsli#L77-L90) · [RTXDI 光源映射](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/TemporalResampling.hlsli#L118-L175)

##### 3.3.3 蓄水池合并与归一化

**默认路径 · Generalized Talbot MIS**

[ReSTIRDITemporal.hlsl](../Engine/Asset/Shaders/Lighting/ReSTIRDITemporal.hlsl) 中的 `RESTIR_DI_TEMPORAL_TALBOT_MIS` 默认为 `1`。实现参考 Lin 等人的 [Generalized Resampled Importance Sampling: Foundations of ReSTIR（SIGGRAPH 2022）](https://graphics.cs.utah.edu/research/projects/gris/sig22_GRIS.pdf) 第 5.6 节公式 36 和第 6.2 节，将带置信权重的合并方式用于 DI 的灯光采样坐标。

本帧和历史分别记为 $c,h$，使用截断后的 $M_h=\min(M_{\mathrm{prev}},20M_c)$。对每个有效代表 $Y_i$，在两个表面分别评估**同一个灯光样本**。先计算该来源的 MIS 份额，再流入蓄水池。

$$
m_i(Y_i)=\frac{M_i q_i(Y_i)}{M_c q_c(Y_i)+M_h q_h(Y_i)},\qquad
w_i=q_c(Y_i)W_i m_i(Y_i),\quad i\in\{c,h\}.
$$

按 $w_c,w_h$ 竞争，获胜后写入 $W_{\mathrm{out}}=(w_c+w_h)/q_c(Y)$。MIS 份额已包含 $M_i$，竞争时不再乘计数。空代表的候选权重为零，已接纳来源的计数仍参与另一候选的分母。总权重为零时保留下文计算的输出置信权重并清空代表。

在输入固定时，$q_c(Y)W_{\mathrm{out}}$ 与本次抽签结果无关。最终可见性、颜色和跨帧传播仍受获胜样本影响。`RAY_TRACED` 对两个有贡献的候选分别检查历史可见性，每像素最多发出两条历史校正射线。

**MFactor 与历史置信度**

Talbot 路径默认启用 `RESTIR_DI_TEMPORAL_M_FACTOR=1`。参考 RTXDI [融合时空复用对历史代表的处理](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/SpatioTemporalResampling.hlsli#L113-L125)、[Pairwise MIS 有效计数](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/PairwiseStreaming.hlsli#L55-L58) 和 [MFactor](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/Utils/Math.hlsli#L106-L112)，将置信度衰减用于两个时域代表。记 $u_h,u_c$ 为未遮挡目标评分，分别在上一帧和当前帧对同一个代表求值。

$$
F(Y)=\begin{cases}
1 & u_h(Y)\le 0\ \text{或没有代表},\\
\min(1,u_c(Y)/u_h(Y))^8 & u_h(Y)>0.
\end{cases}
\qquad
M_{\mathrm{out}}=M_c+M_h\min(F(Y_c),F(Y_h)).
$$

两份代表都参与置信度计算，与谁获胜无关。历史代表的当前评分降为零时，直接用它已保存的正评分判定 $F(Y_h)=0$。其余有效候选复用历史可见性校正前的评分，无需额外射线。只将衰减应用于输出 $M$，本轮 MIS 和 $W$ 仍使用截断后的原始 $M_h$。将此宏设为 `0` 或使用下方对照路径时，$M_{\mathrm{out}}=M_c+M_h$。

两张纹理的格式和大小不变。每个已采样像素至少含当帧的一份初始估计。读取时丢弃旧整数编码的非零小计数，防止热重载后将它们误作浮点历史。

**对照路径 · RTXDI DI 获胜后校正**

将 `RESTIR_DI_TEMPORAL_TALBOT_MIS` 设为 `0` 即可使用以下流程。两条路径共享历史查找、灯光映射、计数上限和最终着色。

**先合并，决定留下谁。** 本帧与历史的代表分别记为 $Y_c$ 和 $Y_h$，它们的归一化权重为 $W_c$ 和 $W_h$。历史有效计数取 $M_h=\min(M_{\mathrm{prev}},\texttt{maxHistoryLength}\,M_c)$。没有接纳历史表面时取 $M_h=0$。限制历史计数时沿用输入记录的 $W_h$。把两个代表放到当前表面评分，再使用现有的 `UpdateWeightedReservoir` 流入一个新状态。

$$
a=q_c(Y_c)W_c M_c,\qquad b=q_c(Y_h)W_h M_h,\qquad
S=a+b,\qquad M=M_c+M_h.
$$

抽取 $u\in[0,1)$，在 $uS<b$ 时让历史代表替换本帧代表。历史获胜概率为 $b/S$。**这次抽签决定样本引用、当前评分和获胜来源，累计权重与计数始终包含两个已接纳的来源。** 权重为零的来源没有机会获胜，但仍可携带计数。整个合并的权重为零时，输出无代表的记录并保留有效计数。 [现有加权更新](../Engine/Asset/Shaders/Lib/Sample/WeightedReservoir.hlsli#L4-L8) · [RTXDI 合并函数](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/Reservoir.hlsli#L179-L222)

**再归一化，决定留下的样本贡献多少。** 这时只评估获胜的那一个样本 $Y$。把它放在当前表面和历史表面，得到 $q_c(Y)$ 与 $q_h(Y)$。`BASIC` 使用未遮挡评分。`RAY_TRACED` 在 $q_h(Y)>0$ 时查询上一帧的可见性，确认遮挡后令 $q_h(Y)=0$。上一帧 TLAS 不可用时采用 `BASIC`。RTXDI 的 `pi`、`piSum` 和最终权重如下。

$$
D=M_c q_c(Y)+M_h q_h(Y),\qquad
\pi=
\begin{cases}
q_c(Y), & \text{本帧代表获胜},\\
q_h(Y), & \text{历史代表获胜},
\end{cases}
\qquad
W_{\mathrm{out}}=\frac{S\,\pi}{q_c(Y)\,D}.
$$

分母用各个已接纳来源对**同一个获胜样本**的评分，分子取这个样本实际来自的表面评分。例如本帧代表赢了，历史侧也要评估本帧代表。归一化的分母为零时输出零权重。结果写回获胜样本引用、当前表面的 $q_c(Y)$、$W_{\mathrm{out}}$ 和累计 $M$。只有当帧来源参与时，公式退化为当帧权重，可以直接透传当帧记录。 [RTXDI 时域偏差校正](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/TemporalResampling.hlsli#L177-L213) · [RTXDI 权重归一化](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/Reservoir.hlsli#L224-L232)

例如本帧和历史的合并权重分别为 $8$ 和 $14$，则 $S=22$，历史以 $14/22$ 的概率获胜。若历史获胜，$M_c=1$、$M_h=7$，且该样本在当前表面的评分是 $0.5$、历史表面的评分是 $1$，则 $D=7.5$、$\pi=1$，写回 $W_{\mathrm{out}}\approx5.867$、`targetPdf=0.5` 和 `M=8`。当前灯内 PDF 为 $4$ 时，最终着色乘数为 $W_{\mathrm{out}}/4\approx1.467$。

##### 3.3.4 已接入的可见性筛选

- **初始可见性始终开启。** [初始 RIS](../Engine/Asset/Shaders/Lighting/ReSTIRDISampling.hlsl#L61) 仅检查获胜代表。全局 BRDF 射线命中发光网格时直接通过，其他代表按量化坐标重建后做保守遮挡查询，发光网格还要检查原始接收射线。通过时写 `visibility=1`，失败时清空代表并保留 `M=1`。 [RTXDI 初始可见性筛选](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/InitialSampling.hlsli#L593-L616) · [RTXDI 丢弃遮挡样本](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/Reservoir.hlsli#L71-L88)
- **上一帧可见性。** `RAY_TRACED` 在历史表面向历史灯样本查询，用已有的上一帧 TLAS 和保守的 opaque 查询。其结果参与历史侧归一化。按 SDK 默认关闭 `enableVisibilityShortcut`。 [SparkEngine 上一帧 TLAS 绑定](../Engine/Code/RunTime/Feature/Render/Feature/Lighting/LightHistoryGradientPass.cpp#L127-L153) · [Full Sample 时域可见性查询](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/RtxdiApplicationBridge/RAB_VisibilityTest.hlsli#L60-L69)
- **最终着色。** 当前初始代表获胜时复用可见性，直接写灯距。历史代表获胜时清除 `FoundByBrdf`、`visibility` 和 `hitT`，由 `DirectLightingPass` 查询当前接收点的最近遮挡物，写回最终可见性及 RELAX 距离。 [SparkEngine BRDF 命中与阴影分支](../Engine/Asset/Shaders/Lib/RayTracing/RayTracingDirectLighting.hlsli#L15-L58) · [RELAX 距离写入](../Engine/Asset/Shaders/Lighting/DirectLighting.hlsl#L92-L110)

#### 3.4 后续实施顺序

Boiling Filter 和空间复用已接入，空间 Pass 待编译和画面验证。下一步确定 Disocclusion Boost 的历史长度阈值。

| 顺序 | 工作项 | 主要改动 |
| --- | --- | --- |
| 1 | [Boiling Filter](#341-boiling-filter) | 时域归一化后丢弃异常大权重 |
| 2 | [空间复用](#342-空间复用) | 从当帧邻居合并代表，输出最终蓄水池 |
| 3 | [Disocclusion Boost](#343-disocclusion-boost) | 为历史不足的像素增加空间候选 |
| 4 | [法线方差与粗糙度修正](#344-法线方差与粗糙度修正) | 减少高频法线导致的镜面闪烁，控制置换 |
| 5 | [Delta 镜面反射](#345-delta-镜面反射) | 将理想镜面项交给独立反射路径 |
| 6 | [梯度历史来源](#346-梯度历史来源) | `RTXDIGradientPass` 已读取时域查找实际命中的像素 |

**参数依据。** 以下列出 SDK 默认值与 Full Sample 质量预设供对照。SparkEngine 当前时域设置见 3.3 节。[SDK 默认值](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Source/ReSTIRDI.cpp#L47-L80) · [Full Sample 质量预设](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Source/UserInterface.cpp#L137-L205)

| 参数 | SDK 默认 | Medium | Ultra |
| --- | --- | --- | --- |
| 时域 / 空间偏差校正 | BASIC / BASIC | RAY_TRACED / BASIC | RAY_TRACED / RAY_TRACED |
| Boiling Filter | 开启，0.2 | 开启，0.2 | 关闭 |
| 普通 / 增强空间候选配置 | 2 / 8 | 1 / 8 | 4 / 16 |

##### 3.4.1 Boiling Filter

**目标。** 避免个别异常大的归一化权重在后续空间合并和跨帧复用中扩散。过滤依据是蓄水池的 `weight`，不能用亮度 $qW$ 或合并前的累计权重 $S$ 替代。高亮表面本身也可能具有合理的权重。

在 [ReSTIRDITemporal.hlsl](../Engine/Asset/Shaders/Lighting/ReSTIRDITemporal.hlsl) 完成归一化后、写出记录前执行。沿用当前 8×8 线程组，统计非零权重的算术平均值 $\bar W$。组内全零时保持空状态，不做除法。强度 $s\in(0,1]$ 时，丢弃满足下式的记录。

$$
W>\bar W\left(\frac{10}{\max(s,10^{-6})}-9\right)
$$

- 当前固定开启，采用 SDK 默认强度 `0.2`，阈值为 $41\bar W$。例如组内平均权重为 2 时，权重大于 82 的记录会被清空。过滤可能引入偏差。
- **命中阈值时清空整个蓄水池，包括 `M`。** 初始可见性筛选保留一份已知为零的估计，这里则放弃整条异常记录。后续空间 Pass 要允许这类有效表面从邻居重新获得代表。
- 将视图外提前返回改成带有效掩码的加载和写回。视图外线程贡献零权重，所有线程统一到达组内归约和同步点。单独保留历史查找产生的梯度坐标。

[Full Sample 调用位置](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/DI/TemporalResampling.hlsl#L63-L75) · [组内统计与阈值](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/Utils/BoilingFilter.hlsli#L22-L67) · [DI 记录清理](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/BoilingFilter.hlsli#L17-L29)

##### 3.4.2 空间复用

在时域与最终着色之间增加 `ReSTIRDISpatialPass`。时域写入当帧 `ReservoirTemporalSample/Weights`，空间 Pass 只读这对纹理，写独立的 `ReservoirFinalSample/Weights`，避免线程读到邻居刚更新的结果。最终着色和下一帧时域查找继续读 `Final`。

[空间 Shader](../Engine/Asset/Shaders/Lighting/ReSTIRDISpatial.hlsl) 每像素尝试 2 个邻居，半径 32 像素。按四象限分层，在 Shader 中直接计算带相位偏移的 R2 圆盘坐标，不额外绑定偏移表。[邻域序列参考](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Source/RtxdiUtils.cpp#L85-L113) 采用粗糙度相对差上限 0.5，镜面 F0 与漫反射颜色的亮度绝对差上限均为 0.25。[空间 Pass](../Engine/Code/RunTime/Feature/Render/Feature/Lighting/ReSTIRDISpatialPass.h) 默认开启 `kUseRayTracedBiasCorrection`，当帧 TLAS 可用时使用 `RAY_TRACED`，否则回退到 `BASIC`。

1. **选择来源。** 中心像素先参与合并。按 SDK 的分层低差异邻域序列取样，默认半径 32 像素，按 3.4.3 确定尝试次数。过滤越界、无效表面以及深度、法线或材质不相似的邻居。SDK 默认相对深度阈值为 0.1，法线点积下限为 0.5。Full Sample 还比较粗糙度、镜面 F0 亮度和漫反射反照率亮度。
2. **抽取代表。** 将每个接纳来源 $i$ 的样本 $Y_i$ 在中心表面 $c$ 重建，用 $q_c(Y_i)W_iM_i$ 调用 `UpdateWeightedReservoir`。记录获胜来源 $k$，缓存接纳掩码，保证两轮访问相同的邻居。仅携带计数的记录仍贡献 $M_i$。
3. **归一化。** 令 $Y=Y_k$。沿用 3.3.3 的多来源形式，在各接纳表面上重新评估同一个 $Y$。`BASIC` 使用未遮挡评分，`RAY_TRACED` 对邻居侧评分追加当帧保守可见性查询。下式包含中心来源。

$$
S=\sum_i q_c(Y_i)W_iM_i,\qquad M=\sum_i M_i,\qquad
W_{\rm out}=\frac{S\,q_k(Y)}{q_c(Y)\sum_i M_i q_i(Y)}.
$$

4. **写回。** 保留中心获胜者原有的可见性状态。邻居获胜时写入中心的 `targetPdf` 与 `sourcePdf`，清除邻居的 BRDF 命中证明、可见性和距离，由最终着色重新查询。没有正贡献时只保留累计计数。空间合并后的 `M` 可以超过 21，下一帧进入时域合并时再限制历史份数。

[RTXDI 空间合并与归一化](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/SpatialResampling.hlsli#L185-L300) · [材质相似性](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/RtxdiApplicationBridge/RAB_Material.hlsli#L104-L118)

##### 3.4.3 Disocclusion Boost

新露出的表面往往只有当帧的一份估计。在空间合并开始前读取中心时域记录的 `M`，按下面的规则增加邻域搜索预算。两种预算共用相同的表面筛选和归一化。

```hlsl
uint count = numSamples;
if (center.M < targetHistoryLength)
{
    count = max(count, numDisocclusionBoostSamples);
}
count = min(count, 32u);
```

**待定参数为 `targetHistoryLength`。** SDK 默认初始化为 0，照搬此值时不会触发增强。建议先讨论是否取时域上限 20。以普通 2、增强 8 为例，`M=1` 时共尝试 8 个邻居，`M=21` 时尝试 2 个。32 的上限来自接纳掩码的位数。

同屏 fallback 可能继承较大的 `M`，新露出区域未必都会触发增强。先保留 SDK 的计数规则，另行评估是否需要传递匹配类型。`TemporalSamplePositions` 的无效值也可能表示历史没有有效代表，不能单独用来判断反遮挡。

[SDK 参数初始化](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Source/ReSTIRDI.cpp#L67-L80) · [候选数分支](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/SpatialResampling.hlsli#L189-L198)

##### 3.4.4 法线方差与粗糙度修正

**目标。** 减轻曲面和高频法线贴图上的镜面闪烁，并为时域置换提供表面复杂度信息。平整地面的法线方差接近零，理想镜面另按 3.4.5 处理。

1. 在 GBuffer 完成后、初始 RIS 前，按线性深度对 3×3 邻域的单位法线做双边加权。保留平均向量 $\bar N$ 的长度 $l$，不要再次单位化。方向越分散，$l$ 越小。
2. 参考 Full Sample 的粗糙度修正。原始粗糙度 $r\leq0.01$ 时将修正值设为 0，保留镜面路径。其余表面使用下式，$\operatorname{sat}$ 表示限制到 $[0,1]$。

$$
\kappa=\frac{\operatorname{sat}(1-l^2)}{\max(l(3-l^2),10^{-15})},\qquad
r'=\sqrt{\operatorname{sat}(r^2+\kappa)}.
$$

3. 原始值供降噪和复杂度判断使用。初始采样、重采样评分、最终着色及梯度复测统一使用相应帧的修正值。需要确定存储位置，并让上一帧表面也能读取对应的修正值。
4. Full Sample 用 $r < r'\cdot\texttt{permutationSamplingThreshold}$ 标记复杂表面并关闭置换。SparkEngine 当前的 [CanPermuteTemporalHistory](../Engine/Asset/Shaders/Lib/Temporal/TemporalHistoryValidation.hlsli#L286) 检查深度和法线突变。接入时保留轮廓保护，另行确定复杂度阈值。

[Full Sample GBuffer 后处理](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/PostprocessGBuffer.hlsl) · [IsComplexSurface](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/RtxdiApplicationBridge/RAB_LightSampling.hlsli#L129-L139)

##### 3.4.5 Delta 镜面反射

SparkEngine 当前对 GGX 求值采用 [0.045 的感知粗糙度下限](../Engine/Asset/Shaders/Lib/BRDF/Constants.hlsli#L8)。这会把理想镜面近似为很窄的连续波瓣，少数灯光样本可能产生极高评分。Full Sample 将求值粗糙度低于 `0.03` 的镜面项交给独立的反射路径。这个分界值与 3.4.4 中保留镜面材质的 `0.01` 用途不同。

- **直接光职责。** 极光滑表面仍由 ReSTIR DI 处理漫反射。同步调整初始 BRDF 提议、MIS 密度、时空目标评分、最终着色和梯度复测，避免继续为已经分离的镜面项分配权重。其他粗糙表面继续使用 GGX。
- **反射路径。** 沿 $R=\operatorname{reflect}(-V,N)$ 跟踪镜面射线，按 Fresnel 和采样概率计算贡献。明确发光网格命中、环境未命中和非发光表面命中的处理，分别确定反射距离与合成位置。
- **接入前要决定的能量归属。** 现有解析灯不一定有可命中的场景几何。逐类决定点光、方向光和矩形灯如何保留现有贡献，并检查环境、SSR 和其他反射路径是否重复计光。独立路径覆盖相应光源后再移除 DI 中对应的镜面项，避免高光消失。还需决定 Delta 结果是否单独合成，以及向 RELAX 提交哪些信号。

[Full Sample 镜面分界](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/RtxdiApplicationBridge/RAB_Material.hlsli#L16) · [DI 评分](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/RtxdiApplicationBridge/RAB_Surface.hlsli#L187-L223) · [最终 BRDF](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/ShadingHelpers.hlsli#L33-L45) · [独立反射与发光命中](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/LightingPasses/BrdfRayTracing.hlsl#L71-L189)

##### 3.4.6 梯度历史来源

[RTXDIGradientPass](../Engine/Code/RunTime/Feature/Render/Feature/Lighting/RTXDIGradientPass.cpp) 读取[时域 Pass](../Engine/Asset/Shaders/Lighting/ReSTIRDITemporal.hlsl) 当帧写出的 `TemporalSamplePositions`。`LightHistoryGradientPass` 仍独立重投影。

1. [梯度 Shader](../Engine/Asset/Shaders/Lighting/RTXDIGradient.hlsl) 遍历探针区域时，按当前像素读取上一帧的绝对像素坐标。跳过无效或越界的配对，不再按运动向量另选历史像素或重复做深度包络验证。整块没有有效配对或历史资源不可用时写零梯度。
2. 选中探针后保留这对坐标。历史亮度、蓄水池、深度和材质都使用匹配坐标。参考位置用对应帧的像素中心、DeviceZ 和带抖动的逆 VP 重建。[ViewBindingSystem](../Engine/Code/RunTime/Feature/Render/Binding/View/ViewBindingSystem.cpp) 保存上一帧实际上传的 `invViewProj`，供梯度复测沿用原始着色的坐标变换。
3. 坐标记录的是时域查找结果。即使当前代表后来获胜，或空间阶段换成另一盏灯，也保留原配对。同屏 fallback 不提供梯度来源。
4. 跨帧复测先用 `IsReSTIRDILightMappingValid` 检查灯光映射。映射失败时另一帧贡献为零。映射成功后使用另一帧的 TLAS 重新测试可见性，原帧的 BRDF 命中证明只对原接收点有效。Full Sample 还检查来源的帧龄。当前引擎每帧完成最终可见性查询或沿用本帧证明，若以后允许跨帧复用可见性，需同步补齐帧龄与空间偏移判定。

**接收点位移。** [GBuffer](../Engine/Asset/Shaders/GBuffer/GBuffer.hlsl) 在顶点阶段计算含材质偏移的当帧世界坐标减上一帧世界坐标，插值后写入第 8 个颜色附件 `GBufferWorldMotion`（RGBA16F，XYZ 为位移，W 为有效标志）。仅使用当帧纹理。历史无效、位移非有限或超出 FP16 范围时跳过配对。原有 `Velocity` 和 `ResolvedVelocity` 继续提供屏幕运动。

梯度从当前像素读取位移。以上一帧为参考时加上位移，以当前帧为参考时减去位移。这样相机运动、投影抖动和时域搜索偏移都不会计入几何位移。邻域匹配时，上一帧参考点仍使用当前像素的位移近似其运动，物体运动边界需要额外验证。

[RTXDI 来源坐标写入](https://github.com/NVIDIA-RTX/RTXDI-Library/blob/main/Include/Rtxdi/DI/TemporalResampling.hlsli#L118-L154) · [Full Sample 梯度读取](https://github.com/NVIDIA-RTX/RTXDI/blob/main/Samples/FullSample/Shaders/DenoisingPasses/ComputeGradients.hlsl#L43-L95)
