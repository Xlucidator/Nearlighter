# 路径积分器

`PathIntegrator` 计算沿相机射线传回像素的辐射亮度。`render()` 对每个像素生成 `samples_per_pixel` 条相机射线，`trace()` 把每条路径的贡献累积成一个 `FilmSample`，`Film` 对该像素的样本取平均。每条路径的随机序列由渲染种子、像素坐标和样本序号确定，相机和积分器依次从这条序列取样。[像素与路径调度](../src/nearlighter/render/path_integrator.cpp#L77) · [Film](../src/nearlighter/render/film.cpp)

## 一次路径迭代

在表面 P，$\omega_o$ 指向上一点，$\omega$ 指向入射光的来源，$n_s$ 是着色法线。渲染方程将朝 $\omega_o$ 的出射辐射亮度写为表面自发光与散射光之和。

$$
L_o(P,\omega_o)=L_e(P,\omega_o)+
\int f_s(P,\omega_o,\omega)\,L_i(P,\omega)\,|n_s\cdot\omega|\,d\omega .
$$

`trace()` 的一轮处理当前射线抵达的端点。`Emission` 结算第一项，`Scattering` 估计积分项。一轮最多产生一条延续射线。显式采灯额外产生的阴影射线只用于判断可见性。[路径主循环](../src/nearlighter/render/path_integrator.cpp#L116)

| 代码块 | 本轮操作 |
|---|---|
| `Closest Event` | `world().hit()` 查最近事件。命中得到表面或介质记录，逃逸时进入环境。 |
| `Emission` | 表面调用 `material().emission()`，逃逸时沿射线方向查询环境光。把端点发光乘以抵达该点的路径吞吐量和端点权重后入账。逃逸或达到深度上限时结束。 |
| `Scattering` | `material().scattering()` 给出表面的 `BSDF` 或介质的 `PhaseResponse`。纯发光材质返回空散射响应，路径在此结束。 |
| ↳ `Direct Lighting (NEE)` | 启用显式采灯且当前表面有连续散射分量时，`estimateDirect()` 估计可见光源经本次反射产生的直接光。 |
| ↳ `Path Continuation` | 抽取主路径的下一段方向，更新路径吞吐量，从当前点发出延续射线。 |
| `Russian Roulette` | 启用轮盘并达到起始深度后，按存活概率决定是否追踪下一段。 |

## 采样预设

| 预设 | 主路径方向 | 当前点的直接光 |
|---|---|---|
| `path-scattering` | 表面按 BSDF 采方向，介质按相函数采方向。 | 延续射线抵达光源时计入发光。 |
| `path-mixture`（默认） | 存在 `sampling.targets` 且响应有连续分量时，各以一半概率选择材质或目标几何来采方向。其余情况按材质采样。 | 同样沿延续射线取得发光，使用实际混合概率更新吞吐量。目标也可以是普通反射面。 |
| `direct-nee` | 按 BSDF 采方向。 | 显式灯样本估计它能覆盖的直接反射光。相机直视、离散散射或灯提议密度为零时，主路径抵达光源的发光完整计入。 |
| `direct-mis` | 按 BSDF 采方向。 | 对显式灯样本和 BSDF 射线直接看到的发光分别计算 MIS 权重。 |

两个 `path-*` 预设支持表面与均匀介质散射。体发光需要沿光线积分，目前遇到可发光的介质记录会报错。两个 `direct-*` 预设要求可检查的纯表面场景，所有发光表面须支持方向采样。当前阴影查询只计算可见性，介质中的显式直连还需要沿阴影段估计透射率。[预设定义](../include/nearlighter/render/render_settings.h) · [场景校验](../src/nearlighter/render/path_integrator.cpp#L62)

## 显式采灯

下一事件估计（NEE）在着色点 P 抽取一个光源样本，当场求出它的直接光贡献。`estimateDirect()` 的输入是 P 的命中记录和 BSDF，输出是 P 处沿 $\omega_o$ 反射的局部辐射亮度。`trace()` 再乘抵达 P 时的路径吞吐量。[显式采灯](../src/nearlighter/render/path_integrator.cpp#L224)

1. `LightSampler::select()` 从 $N$ 盏灯中等概率选一盏。该灯的 `sampleLi()` 给出从 P 指向灯的方向 $\omega_L$、沿反方向传来的发光和条件方向密度。完整采样密度是选灯概率 $1/N$ 乘以条件密度。对于面积为 $A$ 的均匀采样矩形灯，条件密度为 $r^2/(A|\cos\theta_L|)$，其中 $r$ 是距离，$\theta_L$ 是灯面法线与连线的夹角。常量环境光的条件密度为 $1/(4\pi)$。[选灯](../src/nearlighter/render/light_sampler.cpp) · [矩形灯方向密度](../src/nearlighter/shape/quad.cpp#L77)
2. 几何法线用于判断灯和上一点是否位于表面同一侧。`bsdf.evaluate()` 给出该方向的反射值，着色法线给出投影余弦。理想镜面只向离散方向反射，连续的灯提议恰好抽中镜向的概率为零，因此纯镜面会跳过 NEE。粗糙 GGX 有连续反射分量，可以显式采灯。
3. `spawnRay()` 从 P 发出阴影射线。面积灯的 `endpoint_t` 来自同一条偏移射线与灯面的求交，环境灯的终点在正无穷。只有位于起点与灯之间的命中才遮光。遮挡使可见性 $V$ 取 0，主路径仍会从 P 延续。[面积灯端点](../src/nearlighter/scene/light/area_light.cpp) · [阴影查询](../src/nearlighter/render/path_integrator.cpp#L235)

记 $p_L$ 为完整的灯采样密度，$L_e$ 为灯朝 P 发出的辐射亮度。灯样本给出的估计为

$$
\widehat D_L(P)=
\frac{f_s(P,\omega_o,\omega_L)\,|n_s\cdot\omega_L|\,L_e\,V}{p_L(\omega_L)}
\,w_L(\omega_L).
$$

`direct-nee` 取 $w_L=1$。`direct-mis` 还会在同一方向查询 BSDF 的密度来计算 $w_L$。

## 主路径延续

`response.sample()` 给出方向、散射值、产生该样本的概率、事件标志及折射率比。对于表面，`trace()` 检查样本的反射或透射标志是否与几何法线两侧一致。一次连续表面散射把路径吞吐量 `path_throughput` 从 $\beta_P$ 更新为

$$
\beta_Q=\beta_P\,
\frac{f_s(P,\omega_o,\omega)\,|n_s\cdot\omega|}{p_{\mathrm{sample}}(\omega)} .
$$

$\beta$ 从 RGB 的 $(1,1,1)$ 开始，表示当前点每一单位辐射亮度会给相机样本贡献多少。比如反照率为 0.8 的 Lambertian 有 $f_s=0.8/\pi$，余弦加权采样的 $p_B=|n_s\cdot\omega|/\pi$，这一跳给后续光照乘 0.8。递归追踪在 Q 返回时乘这个因子，迭代追踪在离开 P 时将它累乘进 $\beta_Q$。[延续与吞吐量更新](../src/nearlighter/render/path_integrator.cpp#L180) · [Lambertian](../src/nearlighter/material/surface/lambertian.cpp)

| 采样情况 | 吞吐量使用的分母和散射值 |
|---|---|
| 连续 BSDF | BSDF 等概率选一个 BxDF。给定连续方向时，散射值是各分量求值之和，采样密度是各分量方向密度的平均。`sample()` 返回实际采样密度，`PDF(wo, wi)` 可在给定方向查询同一连续密度。 |
| 理想反射或折射 | `sample.pdf` 是选到该分量并抽到该离散分支的概率。样本直接携带该分支的散射系数所需的值。 |
| 均匀介质 | `PhaseResponse` 提供反照率乘相函数的值，分母为相函数采样密度。体散射的投影因子为 1。 |
| 材质与目标几何混合 | 连续方向使用 $0.5p_{\mathrm{material}}+0.5p_{\mathrm{target}}$。混合材质若抽中离散分支，使用 $0.5$ 乘以材质给出的事件概率。纯离散材质直接按材质采样。 |

`record.spawnRay()` 沿采出的方向产生下一段射线并保留场景时间。表面将起点沿几何法线偏移到出射侧，介质从散射位置出发。[BSDF 采样](../src/nearlighter/material/surface/bsdf.cpp) · [介质响应](../src/nearlighter/material/medium/phase_response.cpp) · [目标混合采样](../src/nearlighter/render/path_integrator.cpp#L271)

## 直接光的 MIS

在 P，NEE 和 BSDF 都能估计**光源直接到达 P 的发光**。BSDF 射线抵达 Q 时，Q 还可能把别处的光散射向 P。P 的 MIS 权重只乘 Q 的自发光。Q 的散射贡献沿主路径传回，并保留已经累积的 $\beta_Q$。

在能显式采灯的表面，`direct-mis` 对两种方法各采一个样本。在候选方向 $\omega$ 上，$p_L$ 和 $p_B$ 分别表示灯提议和 BSDF 提议的密度，平方权重为

$$
w_L(\omega)=\frac{p_L(\omega)^2}{p_L(\omega)^2+p_B(\omega)^2},
\qquad
w_B(\omega)=\frac{p_B(\omega)^2}{p_L(\omega)^2+p_B(\omega)^2}.
$$

| 样本 | 何时计入 | 两个密度的来源 |
|---|---|---|
| 在 P 采灯得到 $\omega_L$ | P 本轮的 `Direct Lighting (NEE)` | 灯样本给出 $p_L$，`bsdf.PDF(wo, wi)` 在 $\omega_L$ 上给出 $p_B$。 |
| 在 P 采 BSDF 得到 $\omega_B$ | 下一轮抵达发光表面或逃逸到环境，在 `Emission` 计入 | P 的 BSDF 样本给出 $p_B$。确定抵达哪盏灯后，`emissionWeight()` 将选到这盏灯的 `PMF` 乘以它在 $\omega_B$ 上的 `PDFLi`，得到 $p_L$。 |

`previous_reflection` 按值保存 P 的命中记录和此次 BSDF 密度。下一轮的命中记录描述的是 Q，灯的 `PDFLi` 仍需从出发点 P 查询。启用显式采灯且实际抽中连续反射时，这对数据才有效。相机首段为空，抽中离散事件或透射时也清空，因此镜面之后看到的灯发光取完整权重。若连续反射抵达的光源在该方向的灯采样密度为零，发光同样取完整权重。[上一跳的保存](../src/nearlighter/render/path_integrator.cpp#L198) · [端点权重](../src/nearlighter/render/path_integrator.cpp#L257)

例如相机射线击中反照率为 0.8 的漫反射墙 P，余弦采样的延续射线抵达 Q，此时 $\beta_Q=0.8$。假设 Q 朝 P 发光 10，沿这条连线 $p_B=0.2$、$p_L=0.4$，则 $w_B=0.2$。这份端点发光给相机贡献 $0.8\times10\times0.2=1.6$。若 Q 的材质同时支持散射，散射又给出 3 单位辐射亮度，这部分给相机贡献 $0.8\times3=2.4$。P 本轮抽到的灯样本另按其自身方向的 $w_L$ 入账。

## 路径终止与输出

`max_depth` 限制已完成的散射次数。深度为 1 时，路径可在 P 散射一次，并在下一轮抵达光源时计入发光。没有散射响应、采样失败或吞吐量为零时，已累积的贡献仍留在该样本中。

`russian_roulette_start_depth` 为 0 时关闭轮盘。启用后，根据 `path_throughput × eta_scale` 的最大颜色通道计算存活概率，上限为 0.95。`eta_scale` 累乘各次折射率比的平方，补偿折射对存活率判断的影响。存活路径的吞吐量除以存活概率。[轮盘处理](../src/nearlighter/render/path_integrator.cpp#L210)

`addContribution()` 将每份贡献计入 beauty，同时按相机到光源之间的散射次数归层。0 次计入 emission，1 次计入 direct，2 次及以上计入 indirect。NEE 的贡献包含当前顶点这一次散射。因此，相机经墙 P 才看见墙 Q 时，Q 的局部直接光会归入整张图的 indirect。三个分层之和在浮点舍入精度内等于 beauty。[贡献归层](../src/nearlighter/render/path_integrator.cpp#L296)
