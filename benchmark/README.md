# Benchmark

本目录保存可复现 benchmark 的静态配置。下载的数据、固定 reference 和运行日志不提交到 Git，需通过脚本显式准备；evaluation 不会隐式联网或改写 reference。

## 使用方式

```bash
# 下载并校验 Cornell GT 和封闭 Bunny，同时生成 Bunny 回归 reference
python3 scripts/prepare_benchmark.py

# 数据已准备后，运行官方/标准工作负载 suite
python3 scripts/evaluate.py --suite benchmark

# 只准备官方 Cornell GT 和 Bunny 网格，跳过 Bunny 参考图
python3 scripts/prepare_benchmark.py --skip-bunny-reference

# 查看完整参数
python3 scripts/prepare_benchmark.py --help
python3 scripts/evaluate.py --help
```

网络访问只发生在 `prepare_benchmark.py` 的显式调用中。下载文件和生成的 Bunny 网格均按 [`datasets.json`](datasets.json) 中的 SHA-256 校验。
该脚本准备 benchmark suite，不生成 quick/full 使用的 RTIOW reference。
三套 suite 的首次完整执行顺序见 [scripts/README.md](../scripts/README.md#首次完整验证)。

## 目录语义

- [`datasets.json`](datasets.json)：来源、校验值、目标路径、使用条件和 reference 生成设置。
- [`scenes/`](scenes/)：benchmark 专用场景；与通用示例场景分开维护。
- `data/`：下载缓存和解包后的官方数据；Git 忽略。
- `references/`：固定线性 PFM reference 及其 manifest；Git 忽略。
- `build/evaluation/`：每次 evaluation 的结果、差值图、日志和报告；Git 忽略。

## Cornell Box

### 数据来源

- 场景尺寸与物体顶点来自 [Cornell Program of Computer Graphics 发布的测量数据](https://web.archive.org/web/20230512133419/https://www.graphics.cornell.edu/online/box/data.html)。
- GT 为 Cornell 发布的 `512 × 512` synthetic RGBE 图像，经逐像素 RGBE 解码后保存为线性 RGB PFM，不做曝光、gamma 或色调映射。
- 源 URL、下载 SHA-256 与生成后 reference SHA-256 分别记录在 [`datasets.json`](datasets.json) 和生成的 `references/cornell_box_official_v1/manifest.json` 中。
- 同目录的 `preview.ppm` 使用 gamma 2.2 显示转换；质量指标仍读取原始线性 `reference.pfm`。

### Nearlighter 适配

- 官方四边形面按相同顶点拆为三角形；长方体底面被地面遮挡，未重复加入。
- 地面使用完整平面；天花板由四个 Quad 拼出灯具开口，单个发光 Quad 填充开口。两者不重叠，避免共面交点竞争造成结构性光照伪影。
- 相机使用官方位置与视向；`vertical_fov = 39.307648°` 由 `25 mm` 垂直成像面和 `35 mm` 焦距换算。Nearlighter 当前使用理想针孔相机。
- Nearlighter 尚未实现光谱渲染。墙面反射率使用常见 Cornell Box linear RGB 代理值，灯具使用固定暖色 RGB radiance；它们不是官方光谱数据的严格 CIE/D65 积分结果，也没有复现官方绝对辐射定标。
- 因材质、光源标定、相机响应和几何孔洞均存在近似，本 case 用于标准构图下的质量趋势检查，不能声明为官方物理配置的像素级复现。

### 指标解释

报告同时保留原始指标和曝光对齐指标。曝光对齐只对 Nearlighter 结果乘一个全局标量：

```text
k = dot(result, reference) / dot(result, result)
```

`exposure_scale` 为该标量，其余 `exposure_aligned_*` 指标使用 `k × result` 计算。该处理只消除单一全局亮度比例，不能补偿色差、构图偏移、材质误差或局部光照误差。原始指标仍需保留并优先用于观察绝对输出变化。

本阶段不设置通过阈值。`completed` 仅表示数据、构建、CTest、渲染和指标计算成功；应结合预览、差值图和历史同 case 结果判断是否正常。

## Stanford Bunny

### 来源与使用条件

原始扫描来自 Greg Turk 和 Marc Levoy，Stanford University Computer Graphics Laboratory。[Stanford 的说明](https://www-graphics.stanford.edu/software/scanview/models/bunny.html)记载了经典 `bun_zipper.ply` 的 5 个开口。开口会让光路漏过实体玻璃的介质边界。

本项目采用 [Morgan McGuire, Computer Graphics Archive, July 2017](https://casual-effects.com/data/) 的 [Stanford Bunny ZIP](https://casual-effects.com/g3d/data10/research/model/bunny/bunny.zip)，档案条目更新于 2017-08-06。该条目标注 Stanford Scan，使用和分发请遵守 [Stanford 的署名与使用条件](https://graphics.stanford.edu/data/3Dscanrep/)。研究使用和免费再分发应保留来源，商业使用需另获许可。

### 两套模型

| 场景 | 网格 | 位置顶点 | 三角形 | 获取方式 |
| --- | --- | ---: | ---: | --- |
| [Cornell 玻璃兔](../assets/scenes/cornell_bunny.json) | [bunny.obj](../assets/models/bunny.obj) | 10002 | 20000 | 随项目提供 |
| [Stanford Bunny v2](scenes/stanford_bunny.json) | `data/stanford_bunny/mcguire_bunny.ply` | 72023 | 144042 | 运行准备脚本 |

压缩包内的 OBJ 实测包含 72027 个位置顶点和 144046 个三角形。两套模型都采用最大的连通分量，去掉了独立的 4 面四面体。面按位置索引连接，忽略分开的纹理和法线索引。加载后由 Nearlighter 根据相邻面的面积加权生成平滑法线。

展示版用 PyMeshLab 2025.7.post1 的二次误差边折叠将主体简化到 20000 面，启用 `preservetopology` 和 `preservenormal`，`qualitythr` 为 0.5。简化工具只用于制作随库发布的 OBJ。两个版本均检查了边界、绕序、非流形边和顶点以及自交。

benchmark 保留主体顶点和三角形的原始顺序，以小端二进制 PLY 保存位置和面索引。场景沿用原有漫反射材质、地面、相机和面光源，通过实例变换适配模型的单位和原点。

### v2 参考图

运行 `python3 scripts/prepare_benchmark.py` 即可从 v1 迁移，无需 `--force`。旧 PLY 和 `stanford_bunny_v1` 目录会保留。v2 的网格、面数和变换已变化，质量与性能指标应在同一版本内比较。

Nearlighter 用 `256 × 256`、`256 SPP`、深度 `12`、`path-mixture`、seed `1` 生成 `references/stanford_bunny_v2/reference.pfm`。这张图只用于本项目的渲染回归。评估默认用 `direct-mis`、seed `0` 和 `16 SPP` 重复三次，三次线性图像的哈希必须相同。

## Mesh 支持范围

- OBJ：位置、纹理坐标、法线、正负索引和多边形扇形三角化。
- PLY：ASCII 与 binary little-endian 1.0；位置、可选法线、常见 UV 名称和多边形面。
- OBJ 的对象、分组、平滑组和材质库记录不改变几何；一个 Scene Mesh 当前绑定一个 Material。
- 不支持 binary big-endian PLY、OBJ/PLY 内嵌材质、切线、骨骼、实例和通用场景层级。
- 多边形使用扇形三角化，适合凸多边形；导入器不负责修复自交、非凸或退化拓扑。
