# 路径积分器

`PathIntegrator` 计算沿相机射线传回像素的辐射亮度。`render()` 对每个像素生成 `samples_per_pixel` 条相机射线，`trace()` 把每条路径的贡献累积成一个 `FilmSample`，`Film` 对该像素的样本取平均。每条路径的随机序列由渲染种子、像素坐标和样本序号确定，相机和积分器依次从这条序列取样。[像素与路径调度](../src/nearlighter/render/path_integrator.cpp#L74) · [Film](../src/nearlighter/render/film.cpp)

同步渲染在每个像素一次算完目标 SPP。渐进渲染每轮为每像素追加一个样本，两者共用同一行采样逻辑。详见[渐进渲染与 GUI](progressive-rendering.md)。

## 一次路径迭代

在表面 P，$\omega_o$ 指向上一点，$\omega$ 指向入射光的来源，$n_s$ 是着色法线。渲染方程将朝 $\omega_o$ 的出射辐射亮度写为表面自发光与散射光之和。

$$
L_o(P,\omega_o)=L_e(P,\omega_o)+
\int f_s(P,\omega_o,\omega)\,L_i(P,\omega)\,|n_s\cdot\omega|\,d\omega .
$$

`trace()` 的一轮处理当前射线抵达的端点。`Emission` 结算第一项，`Scattering` 估计积分项。若 P 是雾中的一次碰撞，当前模型只有散射项。两种顶点都最多产生一条延续射线。显式采灯额外产生的阴影射线只检查从 P 到灯的直线段。[路径主循环](../src/nearlighter/render/path_integrator.cpp#L114)

| 代码块 | 本轮操作 |
|---|---|
| `Closest Event` | `world().hit()` 查最近事件。命中得到表面或介质记录，逃逸时进入环境。 |
| `Emission` | 表面调用 `material().emission()`，逃逸时沿射线方向查询环境光。把端点发光乘以抵达该点的路径吞吐量和端点权重后入账。逃逸或达到深度上限时结束。 |
| `Scattering` | `material().scattering()` 给出表面的 `BSDF` 或介质的 `PhaseResponse`。纯发光材质返回空散射响应，路径在此结束。 |
| ↳ `Direct Lighting (NEE)` | 启用显式采灯、有灯可选且响应有连续分量时，`estimateDirectLight()` 估计从光源直接到达 P 再散射向上一点的光。 |
| ↳ `Path Continuation` | 抽取主路径的下一段方向，更新路径吞吐量，从当前点发出延续射线。 |
| `Russian Roulette` | 启用轮盘并达到起始深度后，按存活概率决定是否追踪下一段。 |

## 采样预设

| 预设 | 主路径方向 | 当前点的直接光 |
|---|---|---|
| `path-scattering` | 表面按 BSDF 采方向，介质按相函数采方向。 | 延续射线抵达光源时计入发光。 |
| `path-mixture` | 存在 `sampling.targets` 且响应有连续分量时，各以一半概率选择材质或目标几何来采方向。其余情况按材质采样。 | 同样沿延续射线取得发光，使用实际混合概率更新吞吐量。目标也可以是普通反射面。 |
| `direct-nee` | 表面按 BSDF、介质按相函数采方向。 | 显式灯样本估计它能覆盖的直接光。相机直视、离散散射或灯采样密度为零时，主路径抵达光源的发光完整计入。 |
| `direct-mis`（默认） | 表面按 BSDF、介质按相函数采方向。 | 对显式灯样本和延续射线直接看到的发光分别计算 MIS 权重。 |

四种预设都支持表面与均匀介质散射。两个 `direct-*` 预设要求场景可检查，所有发光表面都支持方向采样。体积自发光需要沿光线积分，目前遇到可发光的介质记录会报错。[预设定义](../include/nearlighter/render/render_settings.h) · [场景校验](../src/nearlighter/render/path_integrator.cpp#L62)

## 表面与介质的散射响应

到达 P 后，积分器只调用一次 `Material::scattering(record)`。返回值 `scattering` 持有本次命中的散射响应。`response` 指向其中的 `BSDF` 或 `PhaseResponse`，两者实现同一套方向采样接口。空响应或空 BSDF 结束路径，已经结算的发光仍然保留。[散射入口](../src/nearlighter/render/path_integrator.cpp#L161) · [介质材质](../src/nearlighter/material/medium/homogeneous.cpp)

| 在 P 做的事 | 表面 | 均匀介质 |
|---|---|---|
| `evaluate(wo, wi)` 求散射值 $F$ | BSDF 值 $f_s$ | 反照率 $\alpha$ 乘相函数 $p$ |
| `PDF(wo, wi)` 查询连续方向密度 $p_S$ | BSDF 采出该方向的密度 | 相函数采出该方向的密度 |
| `sample(wo, sampler)` 延续路径 | 采样反射或折射方向 | 采样体散射方向 |
| 投影因子 $G$ | $\lvert n_s\cdot\omega\rvert$ | $1$ |
| 哪些方向参与显式采灯 | 连续反射，灯与上一点位于几何表面同侧 | 当前各向同性相函数覆盖整个球面 |

表面上的光照按投影面积计量。介质碰撞点没有法线，也没有需要投影的面积。后面的两个估计都使用 $F\,G$，因此在介质点直接用 $\alpha p$。[介质方向响应](../src/nearlighter/material/medium/phase_response.cpp)

## 显式采灯

下一事件估计（NEE）在 P 抽取一个光源样本。`estimateDirectLight()` 接收 P 的命中记录和散射响应，返回这盏灯经 P 散射向上一点的局部贡献。`trace()` 再乘抵达 P 时的路径吞吐量。[显式采灯](../src/nearlighter/render/path_integrator.cpp#L229)

1. `LightSampler::select()` 从 $N$ 盏灯中等概率选一盏。该灯的 `sampleLi()` 给出从 P 指向灯的方向 $\omega_L$、沿反方向传来的发光和条件方向密度。完整采样密度是选灯概率 $1/N$ 乘以条件密度。对于面积为 $A$ 的均匀采样矩形灯，条件密度为 $r^2/(A|\cos\theta_L|)$，其中 $r$ 是距离，$\theta_L$ 是灯面法线与连线的夹角。常量环境光的条件密度为 $1/(4\pi)$。[选灯](../src/nearlighter/render/light_sampler.cpp) · [矩形灯方向密度](../src/nearlighter/shape/quad.cpp#L77)
2. `response.evaluate()` 求该方向的散射值。表面额外检查几何法线两侧并计算投影。纯镜面只有离散方向，连续采灯恰好抽中镜向的概率为零，因此跳过 NEE。粗糙 GGX 和当前的相函数都可以显式采灯。若散射值为零，例如纯吸收雾，直接返回零。[散射求值](../src/nearlighter/render/path_integrator.cpp#L241)
3. `spawnRay()` 从 P 发出阴影射线。面积灯的 `endpoint_t` 来自同一起点和方向的射线与灯面的求交，环境灯的终点在正无穷。到灯之前若命中表面或发生介质碰撞，本次直连取 $\widehat V=0$，否则取 1。两种结果都不决定主路径是否延续。[面积灯端点](../src/nearlighter/scene/light/area_light.cpp) · [阴影查询](../src/nearlighter/render/path_integrator.cpp#L251)

记 $p_L$ 为完整的灯采样密度，$L_e$ 为灯朝 P 发出的辐射亮度。灯样本给出的估计为

$$
\widehat D_L(P)=
\frac{F(P,\omega_o,\omega_L)\,G(\omega_L)\,L_e\,\widehat V}{p_L(\omega_L)}
\,w_L(\omega_L).
$$

`direct-nee` 取 $w_L=1$。`direct-mis` 还会在同一方向查询散射密度 $p_S$ 来计算 $w_L$。

### 阴影段的透射率

设阴影射线从 P 指向灯，在雾中经过的长度是 $d$。`world().hit()` 也会查询雾所在的 `Primitive`。`ExponentialFreeFlight::hit()` 先把雾的内部区间裁剪到阴影段，再用随机数 $U$ 抽取下一次碰撞的距离 $s$。如果 P 已经在雾里，距离就从 P 开始量。[自由程采样](../src/nearlighter/render/hit/exponential_free_flight.cpp)

$$
s=-\frac{\ln U}{\sigma_t},\qquad
\Pr(s>d)=e^{-\sigma_t d}=T(d).
$$

雾的边界只限定采样区间。只要沿途没有另一个表面挡光，阴影查询返回“通过”的概率就等于透射率 $T$。例如 $T=0.5$ 时，大约一半样本保留完整贡献，一半为零。若再给通过的样本乘 0.5，平均只剩 0.25。这里用一次随机判断估计透射率，代价是额外的采样噪声。

**同一个碰撞在两类射线上的作用不同。** 假设沿 P 到灯的方向先在雾中碰到 Q。阴影射线只问灯能否直达 P，遇到 Q 就返回零。若主路径射线遇到 Q，下一轮会在 Q 继续采灯和散射。光经过 Q 再到 P，已经多了一次散射。

**抵达 P 的自由程也已计入。** 从雾的入口到 P 走了 $x$ 时，碰撞距离密度是 $T(x)\sigma_t$，体散射积分中的对应因子是 $T(x)\sigma_s$。两者相除得到 $\sigma_s/\sigma_t=\alpha$。这就是 `PhaseResponse` 的反照率。P 到灯是另一段路，透射率由这次阴影查询估计。

## 主路径延续

`response->sample()` 给出方向、散射值、产生该样本的概率、事件标志及折射率比。对于表面，`trace()` 检查样本的反射或透射标志是否与几何法线两侧一致。一次连续散射把路径吞吐量 `path_throughput` 从 $\beta_P$ 更新为

$$
\beta_Q=\beta_P\,
\frac{F(P,\omega_o,\omega)\,G(\omega)}{p_{\mathrm{sample}}(\omega)} .
$$

$\beta$ 从 RGB 的 $(1,1,1)$ 开始，表示当前点每一单位辐射亮度会给相机样本贡献多少。比如反照率为 0.8 的 Lambertian 有 $f_s=0.8/\pi$，余弦加权采样的 $p_S=|n_s\cdot\omega|/\pi$，这一跳给后续光照乘 0.8。递归追踪在 Q 返回时乘这个因子，迭代追踪在离开 P 时将它累乘进 $\beta_Q$。[延续与吞吐量更新](../src/nearlighter/render/path_integrator.cpp#L183) · [Lambertian](../src/nearlighter/material/surface/lambertian.cpp)

| 采样情况 | 吞吐量使用的分母和散射值 |
|---|---|
| 连续 BSDF | BSDF 等概率选一个 BxDF。给定连续方向时，散射值是各分量求值之和，采样密度是各分量方向密度的平均。`sample()` 返回实际采样密度，`PDF(wo, wi)` 可在给定方向查询同一连续密度。 |
| 理想反射或折射 | `sample.pdf` 是选到该分量并抽到该离散分支的概率。样本直接携带该分支的散射系数所需的值。 |
| 均匀介质 | `PhaseResponse` 提供反照率乘相函数的值，分母为相函数采样密度。体散射的投影因子为 1。 |
| 材质与目标几何混合 | 连续方向使用 $0.5p_{\mathrm{material}}+0.5p_{\mathrm{target}}$。混合材质若抽中离散分支，使用 $0.5$ 乘以材质给出的事件概率。纯离散材质直接按材质采样。 |

`record.spawnRay()` 沿采出的方向产生下一段射线并保留场景时间。表面将起点沿几何法线偏移到出射侧，介质从散射位置出发。[BSDF 采样](../src/nearlighter/material/surface/bsdf.cpp) · [介质响应](../src/nearlighter/material/medium/phase_response.cpp) · [目标混合采样](../src/nearlighter/render/path_integrator.cpp#L285)

## 直接光的 MIS

在 P，NEE 与材质散射采样都能估计**光源直接到达 P 的发光**。延续射线抵达 Q 时，Q 还可能把别处的光散射向 P。P 的 MIS 权重只乘 Q 的自发光。Q 的散射贡献沿主路径传回，并保留已经累积的 $\beta_Q$。

能显式采灯时，`direct-mis` 对两种方法各采一个样本。$p_L$ 为灯采样密度，$p_S$ 为 BSDF 或相函数的采样密度。**每个样本都在自己的方向上比较两个密度。** 两条射线遇到雾时都按同一自由程分布判断能否通过，权重只需比较方向密度。

$$
w_L(\omega)=\frac{p_L(\omega)^2}{p_L(\omega)^2+p_S(\omega)^2},
\qquad
w_S(\omega)=\frac{p_S(\omega)^2}{p_L(\omega)^2+p_S(\omega)^2}.
$$

| 样本 | 何时计入 | 两个密度的来源 |
|---|---|---|
| 在 P 采灯得到 $\omega_L$ | P 本轮的 `Direct Lighting (NEE)` | 选灯概率乘以灯样本的方向密度得到 $p_L$，`response.PDF(wo, wi)` 在 $\omega_L$ 上给出 $p_S$。 |
| 在 P 采散射方向得到 $\omega_S$ | 下一轮抵达发光表面或逃逸到环境，在 `Emission` 计入 | P 的 `sample->pdf` 给出 $p_S$。确定抵达哪盏灯后，`emissionWeight()` 将选到这盏灯的 `PMF` 乘以它在 $\omega_S$ 上的 `PDFLi`，得到 $p_L$。 |

`previous_scatter` 按值保存 P 的命中记录 `vertex` 和此次散射方向的密度 `scatter_pdf`。下一轮的命中记录描述的是 Q，灯的 `PDFLi` 仍需从出发点 P 查询。[上一跳的保存](../src/nearlighter/render/path_integrator.cpp#L202)

- P 开启 NEE，主路径实际抽中连续反射或相函数方向时，保存这对数据。即使本次灯样本被遮挡，灯采样仍有机会产生主路径选中的另一个方向。
- P 没有开启 NEE，或混合 BSDF 刚好抽中了理想反射或折射时，清空记录。相机首段也没有上一跳记录。

`emissionWeight()` 在上一跳记录为空时直接返回 1。记录有效时才查询灯在该方向的密度。灯采样覆盖不到这条连接时，发光取完整权重。密度为正且有限时，`direct-mis` 计算散射侧的平方权重，`direct-nee` 将这份端点发光的权重设为 0。[端点权重](../src/nearlighter/render/path_integrator.cpp#L267)

### 漫反射墙与发光表面

相机射线击中反照率为 0.8 的漫反射墙 P，余弦采样的延续射线抵达 Q，此时 $\beta_Q=0.8$。假设 Q 朝 P 发光 10，沿这条连线 $p_S=0.2$、$p_L=0.4$，则 $w_S=0.2$。这份端点发光给相机贡献 $0.8\times10\times0.2=1.6$。若 Q 的材质同时支持散射，散射又给出 3 单位辐射亮度，这部分给相机贡献 $0.8\times3=2.4$。P 本轮抽到的灯样本另按其自身方向的 $w_L$ 入账。

### 雾中的散射点与环境光

假设路径已经在单位雾球中心 P 发生一次碰撞。只看 P 的局部直接光，取 $\alpha=0.8$、$\sigma_t=\ln 2$，球外只有亮度为 1 的均匀环境。每个方向离开雾球都要走 1 个单位，所以通过概率是 0.5。相函数和环境灯都均匀采样球面，$p_S=p_L=1/(4\pi)$。散射值除以任一方向密度都是 0.8。

| `direct-mis` 的两个样本 | 无碰撞离开雾球 | 途中再次碰撞 | 平均直接光 |
|---|---|---|---|
| P 本轮的环境灯样本 | $0.8\times 0.5=0.4$ | 本次直连为 0 | $0.2$ |
| P 的相函数样本 | 下一轮读到环境光，计入 $0.8\times 0.5=0.4$ | 本次直连为 0，在新碰撞点继续积分 | $0.2$ |

这里有两个数值恰好都是 0.5。一个是两种方向密度相等时的 MIS 权重，另一个是阴影段或延续段通过雾球的概率。两份平均贡献之和为 0.4。`direct-nee` 只让环境灯样本估计这份直接光，通过时计入 0.8，平均也是 0.4。

这是给定 P 已经发生碰撞的局部结果。相机位于雾球中心时，第一次碰撞的位置仍是随机的，[单次散射测试](../tests/README.md#雾球的单次散射参考值)还要对这个位置积分。

## 路径终止与输出

`max_depth` 限制已完成的散射次数。深度为 1 时，路径可在 P 散射一次，并在下一轮抵达光源时计入发光。没有散射响应、采样失败或吞吐量为零时，已累积的贡献仍留在该样本中。

`russian_roulette_start_depth` 为 0 时关闭轮盘。启用后，根据 `path_throughput × eta_scale` 的最大颜色通道计算存活概率，上限为 0.95。`eta_scale` 累乘各次折射率比的平方，补偿折射对存活率判断的影响。存活路径的吞吐量除以存活概率。[轮盘处理](../src/nearlighter/render/path_integrator.cpp#L216)

`addContribution()` 将每份贡献计入 beauty，同时按相机到光源之间的散射次数归层。0 次计入 emission，1 次计入 direct，2 次及以上计入 indirect。NEE 的贡献包含当前顶点这一次散射。因此，相机经墙 P 才看见墙 Q 时，Q 的局部直接光会归入整张图的 indirect。三个分层之和在浮点舍入精度内等于 beauty。[贡献归层](../src/nearlighter/render/path_integrator.cpp#L310)
