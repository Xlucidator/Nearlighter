# Scripts

本目录提供 Nearlighter 的集成评估、benchmark 数据准备和固定 reference 生成脚本。所有命令均从项目根目录执行。

## 首次完整验证

三个 suite 使用不同的 reference，首次运行前分别准备：

| suite | reference | 准备入口 |
|---|---|---|
| quick | RTIOW Cornell，64×64 | generate_reference.py |
| full | RTIOW Cornell，256×256 | generate_reference.py |
| benchmark | 官方 Cornell GT、Bunny 高 SPP 回归图 | prepare_benchmark.py |

`prepare_benchmark.py` 完成后可以运行 benchmark。quick 和 full 使用修复 [Cornell 后墙漏交](../docs/hit-calculation.md#薄包围盒的区间裁剪)后的 v2 参考图。
如果本地只有 v1，请用修复后的 Release 构建分别生成 v2，保留 v1 用于历史对照。仅运行缺少的参考图对应的生成命令。

```bash
# 构建并验证两个约定配置
cmake --preset debug
cmake --build --preset debug --parallel
ctest --preset debug
cmake --preset release
cmake --build --preset release --parallel
ctest --preset release

# 首次准备 quick reference
python3 scripts/generate_reference.py \
    --scene assets/scenes/cornell_box_rtow.json \
    --output benchmark/references/cornell_box_rtow_quick_v2/reference.pfm \
    --preview benchmark/references/cornell_box_rtow_quick_v2/preview.ppm \
    --width 64 --height 64 --spp 512 --max-depth 25 --seed 1 \
    --sampling path-mixture --skip-build

# 首次准备 full reference
python3 scripts/generate_reference.py \
    --scene assets/scenes/cornell_box_rtow.json \
    --output benchmark/references/cornell_box_rtow_full_v2/reference.pfm \
    --preview benchmark/references/cornell_box_rtow_full_v2/preview.ppm \
    --width 256 --height 256 --spp 1024 --max-depth 25 --seed 1 \
    --sampling path-mixture --skip-build

# 首次准备外部 benchmark 数据和 reference
python3 scripts/prepare_benchmark.py --skip-build

# 运行三套评估；复用上面已经构建并通过 CTest 的 Release
python3 scripts/evaluate.py --suite quick --skip-build --skip-tests
python3 scripts/evaluate.py --suite full --skip-build --skip-tests
python3 scripts/evaluate.py --suite benchmark --skip-build --skip-tests
```

构建和 CTest 是自动检查；evaluation 的指标和差异图还需要与可信历史结果一起判断。
新生成的自有 reference 是后续回归的起点，不能单独证明本次重构保持了旧实现的结果。

## 集成评估（`evaluate.py`）

### 涉及文件

- [`evaluate.py`](evaluate.py)：评估入口、case 执行和指标计算。
- [`evaluation.json`](evaluation.json)：构建、case 和 suite 配置。
- [`utils.py`](utils.py)：进程、构建、PFM 和报告等共享实现。
- [`../benchmark/datasets.json`](../benchmark/datasets.json)：外部 benchmark 数据与校验配置。
- `benchmark/references/`：固定线性 PFM reference。
- `build/evaluation/`：每次 evaluation 的生成结果。

### 使用方式

```bash
# 日常快速检查
python3 scripts/evaluate.py --suite quick

# 阶段性完整检查
python3 scripts/evaluate.py --suite full

# 官方 Cornell GT 与 Stanford Bunny 工作负载
python3 scripts/evaluate.py --suite benchmark

# 复用已经配置并构建的 executable
python3 scripts/evaluate.py --suite quick --skip-build

# 同时复用 executable 并跳过 CTest
python3 scripts/evaluate.py --suite quick --skip-build --skip-tests

# 查看完整参数
python3 scripts/evaluate.py --help
```

参数语义：

- `--suite <name>`：选择 `evaluation.json` 中的 suite，默认 `quick`。
- `--skip-build` 复用配置目录中的 `Nearlighter-CLI`，跳过配置和构建。
- `--skip-tests`：不执行 evaluation 前置 CTest；不影响是否构建。

当前 suite 定位：

| suite | case 设置 | 主要用途 |
|---|---|---|
| `quick` | 64×64、8 SPP、深度 8 | 快速确认构建、测试、场景加载、渲染和比较流程正常 |
| `full` | 256×256、128 SPP、深度 25 | 检查图像回归，并提供较稳定的性能样本 |
| `benchmark` | 官方 Cornell 512×512、64 SPP；Bunny 256×256、16 SPP × 3 | 外部 GT 质量比较与 Mesh/BVH 性能工作负载 |

`quick` 渲染时间很短、采样数很低，不适合严肃的性能比较或最终画质判断。
`benchmark` 依赖显式准备的数据，首次使用前运行 `python3 scripts/prepare_benchmark.py`；evaluation 本身不会联网或生成 reference。

### 配置语义

[`evaluation.json`](evaluation.json) 的顶层分为三部分：

- `build`：构建目录和 CMake configuration。
- `cases`：完整测评单元，包括 scene、render、单一 reference 和 metrics。
- `suites`：一次 evaluation 需要执行的 case 集合。

case 使用固定 seed，结果在相同实现和运行环境中可复现。测试 seed 与 reference seed 可以不同，使比较结果反映独立采样序列之间的误差，而不是复用同一组随机样本。

### 实现逻辑

```text
读取 evaluation.json
        ↓
创建独立 run 目录和初始 manifest
        ↓
配置并构建指定 configuration
        ↓
运行 CTest
        ↓
按 suite 执行各 case 的确定性渲染
        ↓
读取 result.pfm 和固定 reference.pfm
        ↓
计算线性 RGB 指标和绝对差值图
        ↓
归档日志、case 报告、manifest 和 summary
```

普通 evaluation 只读取 reference，不会生成、更新或覆盖它。reference 缺失、尺寸不匹配、构建失败、CTest 失败或渲染失败都会终止本次 evaluation，并在 `manifest.json` 中记录失败状态和原因。

### 输出结构

```text
build/evaluation/
├── latest.json
└── runs/<run-id>/
    ├── cases/<case-name>/
    │   ├── difference.pfm
    │   ├── difference-exposure-aligned.pfm  # 仅曝光对齐 case
    │   ├── metrics.json
    │   ├── preview.ppm
    │   ├── preview-exposure-aligned.ppm  # 仅曝光对齐 case
    │   ├── reference.ppm
    │   ├── resolved-config.json
    │   └── result.pfm
    ├── logs/
    │   ├── build.log
    │   ├── configure.log
    │   ├── ctest.log
    │   └── <case-name>-repeat-<n>.log
    ├── manifest.json
    └── summary.json
```

- `latest.json`：最后一次 evaluation 的 run id；后运行的 suite 会覆盖该指针。
- `summary.json`：本次运行的全部 case、指标和渲染性能汇总。
- `manifest.json`：状态、Git、配置哈希、编译器、主机和 case 产物哈希。
- `metrics.json`：单个 case 的渲染设置、指标和性能数据。
- `preview.ppm`：显示用结果，适合直接检查构图、颜色和噪声。
- `preview-exposure-aligned.ppm`：乘以报告中的全局曝光系数后的结果预览；仅在 case 请求 `exposure_scale` 时生成。
- `reference.ppm`：与结果采用相同 gamma 2.2 显示转换的 GT/reference 预览；仅供直观对照。
- `result.pfm`：未做显示变换的线性 RGB 浮点结果。
- `difference.pfm`：result 与 reference 的逐通道绝对差值。
- `difference-exposure-aligned.pfm`：全局曝光缩放后的绝对差值；仅在 case 请求 `exposure_scale` 时生成。

所有 evaluation 产物均位于被 Git 忽略的 build tree 中。

### 图像指标

设线性 RGB 输出为 $I_i$，reference 为 $R_i$，通道总数为 $N=3WH$，reference 最大通道值为 $P=\max_i R_i$。

| 指标 | 定义 | 数值方向 | 适合判断 |
|---|---|---|---|
| MSE | $\frac{1}{N}\sum_i(I_i-R_i)^2$ | $\downarrow$ | 同一 case 下的总体平方误差 |
| RMSE | $\sqrt{\mathrm{MSE}}$ | $\downarrow$ | 与线性 RGB 数值同量纲的典型误差幅度 |
| relative MSE | $\frac{\sum_i(I_i-R_i)^2}{\sum_iR_i^2}$ | $\downarrow$ | 误差能量相对 reference 能量的比例 |
| PSNR | $10\log_{10}(P^2/\mathrm{MSE})$ | $\uparrow$ | 同一 reference 下更直观的对数误差比较 |

Cornell 官方 case 另报告 `exposure_scale` 与 `exposure_aligned_*`。其中
$k=\operatorname{dot}(I,R)/\operatorname{dot}(I,I)$，对齐指标使用 $kI$ 与 $R$ 比较；它只消除全局亮度比例，不能修复颜色、几何或局部光照差异。

指标使用原则：

- 只比较同一个 case、同一个 reference 的多次结果；MSE 和 RMSE 不具有跨场景通用阈值。
- relative MSE 乘以 100% 表示误差能量占比，不是平均像素百分比误差。
- PSNR 依赖 reference peak。HDR 场景中的高亮光源会增大 peak，因此不能把不同场景的 PSNR 直接横向比较。
- MSE 为零时，控制台显示 `infinite` PSNR，JSON 中对应值为 `null`。
- 指标突然恶化时应检查 `difference.pfm`：随机散斑通常是采样误差；边缘错位、整体偏色、翻转或局部成片差异更可能是实现回归。

evaluation 当前没有自动通过阈值。`completed` 只表示构建、CTest、渲染和指标计算成功，画质是否正常仍需与可信历史结果和差异图结合判断。

### 性能参数

- `timing_schema_version`：当前为 `2`，表示场景加速结构和灯光已在 Scene 构造时准备。
  旧日志未声明版本时记为 `1`；比较历史分阶段耗时前必须核对这个字段。
- `scene_load_seconds`：JSON、纹理和 Mesh 读取，加上 Scene 的递归检查、灯面放置、
  最终 BVH 和光源集合构建时间。CLI 另列 Scene assembly、Acceleration build、Light build；
  混合子树移出发光面后重组局部 BVH 的时间计入 Scene assembly。
- `preparation_seconds`：本次兼容性检查、相机像素几何、光源选择器、Film 和积分器
  对象的总准备时间。复用同一 Scene 不会再次构建 world 或发现光源。
- `integration_seconds`：Renderer 核心积分时间；不包括准备、进度回调和图像文件 I/O。
- `sample_count`：`width × height × samples_per_pixel`，即 primary sample 总数。
- `samples_per_second`：`sample_count / integration_seconds`；越高越好，是当前最适合比较积分性能的参数。
- CLI 另报告 camera/continuation/shadow rays、surface/medium interactions、
  mean path length，以及 max-depth、RR、invalid-PDF 和 non-finite contribution
  终止计数。场景构建移入 load 后，不能单独把 preparation 的下降解释为总耗时改善；
  完整准备成本需要合看 scene_load 与 preparation。

case 设置 `repetitions` 后，报告会保存每次测量及 minimum、median、maximum，顶层耗时字段取 median。性能必须在同一机器、同一 configuration、同一 case 和相近系统负载下比较；不要用一次极短的 `quick` 时间判断小幅变化。

### 快速检查结果

evaluation 完成后，按以下顺序检查：

1. 终端无 `ERROR`，最后输出 `Evaluation completed`。
2. `manifest.json` 的 `status` 为 `completed`，并确认 Git、configuration 和主机环境可比。
3. `logs/ctest.log` 中全部测试通过。
4. 打开 `preview.ppm`，检查构图、颜色、曝光和噪声是否存在明显异常。
5. 查看 `summary.json`：同一 case 下 MSE、RMSE、relative MSE 不应突然升高，PSNR 不应突然降低。
6. 发生指标变化时查看 `difference.pfm`，判断差异是随机噪声还是结构性错误。
7. 比较 `samples_per_second`；性能判断以相同 case 的多次 Release 结果为准。

```bash
# 查看最后一次运行的索引
python3 -m json.tool build/evaluation/latest.json

# 将终端输出的实际 run 目录填入这里
RUN_DIR="build/evaluation/runs/<run-id>"

# 查看本次状态、环境和复现信息
python3 -m json.tool "$RUN_DIR/manifest.json"

# 查看全部 case 的质量与性能汇总
python3 -m json.tool "$RUN_DIR/summary.json"

# 查看 CTest 日志
less "$RUN_DIR/logs/ctest.log"
```

## Benchmark 准备（`prepare_benchmark.py`）

### 涉及文件

- [`prepare_benchmark.py`](prepare_benchmark.py)：显式下载、校验、转换与 reference 准备入口。
- [`utils.py`](utils.py)：RGBE/PFM、构建、渲染和报告共享实现。
- [`../benchmark/datasets.json`](../benchmark/datasets.json)：来源 URL、SHA-256、目标路径和生成设置。
- [`../benchmark/README.md`](../benchmark/README.md)：数据依据、场景适配、许可和指标限制。

### 使用方式

```bash
# 准备 Cornell 官方 GT、封闭 Bunny 网格和 v2 参考图
python3 scripts/prepare_benchmark.py

# 只准备 Cornell GT 和 Bunny 网格，跳过 Bunny 参考图
python3 scripts/prepare_benchmark.py --skip-bunny-reference

# 复用现有 Release executable 生成 Bunny reference
python3 scripts/prepare_benchmark.py --skip-build

# 重新下载并替换已经准备的产物
python3 scripts/prepare_benchmark.py --force

# 查看完整参数
python3 scripts/prepare_benchmark.py --help
```

### 实现逻辑

脚本只在被显式调用时访问网络。Cornell RGBE 和 McGuire 的 Bunny ZIP 先下载到临时文件，SHA-256 正确后才替换缓存。Bunny 转换只用 Python 标准库，读取指定 OBJ 的位置和三角形，检查每条边是否恰好有两次相反方向的引用，再提取最大连通分量。输出的小端二进制 PLY 会校验顶点数、面数与 SHA-256，复用缓存时也检查文件哈希。

Cornell RGBE 被解码为线性 PFM，同时生成 gamma 2.2 的显示用 `preview.ppm`。
已有 PFM 缺少预览时，只补生成预览。
Bunny 使用封闭网格和固定场景生成 `stanford_bunny_v2` 高 SPP 回归图，保留历史 v1 文件。复用已有参考图时核对 manifest 中的场景、网格、渲染设置和图像哈希。具体来源与适配见 [benchmark/README.md](../benchmark/README.md#stanford-bunny)。

## Reference 生成（`generate_reference.py`）

### 涉及文件

- [`generate_reference.py`](generate_reference.py)：单个固定 reference 的显式生成入口。
- [`utils.py`](utils.py)：构建、渲染命令、PFM 读取和日志等共享实现。
- `benchmark/references/`：约定的固定 reference 存放目录。

### 使用方式

quick/full 的生成命令见上面的[首次完整验证](#首次完整验证)。
自定义 reference 可按以下参数指定场景、路径和采样设置。

主要参数：

- `--scene`：源场景 JSON 路径。
- `--output`：线性 PFM reference 路径，必须使用 `.pfm` 后缀。
- `--preview`：显示用 PPM 路径；省略时使用 output 的同名 `.ppm`。
- `--width`、`--height`、`--spp`、`--max-depth`、`--seed`：固定渲染设置。
- `--build-directory`、`--configuration`：构建目录和 configuration，默认 `build/release` 与 `Release`。
- `--skip-build`：复用已有 executable。
- `--force`：显式允许替换已有 reference 和 preview。

### 实现逻辑

脚本默认配置并构建 Release，但不运行 CTest。渲染首先写入临时 PFM 和 PPM；PFM 能被正常读取且尺寸与参数一致后，临时文件才替换目标文件。目标已存在时默认拒绝覆盖，避免日常 evaluation 意外改变基准。

reference 和 preview 写入各自指定路径，构建与渲染日志写入 output 父目录下的 `logs/`。固定 reference 位于被 Git 忽略的 `benchmark/references/`；Git 保留 benchmark 配置、专用场景、说明文档和目录骨架。

### Reference 使用原则

- 只从已经人工确认正确、工作区干净且可追溯的实现生成正式 reference。
- 使用明显高于 evaluation case 的 SPP，降低 reference 自身的 Monte Carlo 噪声。
- 使用独立 seed，避免 result 与 reference 复用同一采样序列。
- 替换 reference 属于显式基线变更，应同步检查场景、参数和评价指标，不要用 `--force` 掩盖未知回归。
- 自生成 reference 只能验证相对历史行为，不能独立证明渲染结果在物理意义上正确；正式 benchmark 应优先使用可信外部 Ground Truth。

## 路径采样策略

评估配置的 `render.sampling` 和 reference 脚本的 `--sampling` 接受相同的预设。
可选值为 `path-scattering`、`path-mixture`、`direct-nee`、`direct-mis`，省略时使用 `direct-mis`。本文开头的 Cornell v2 生成命令和 [Bunny v2 配置](../benchmark/datasets.json) 显式指定 `path-mixture`。
四种预设都支持均匀介质散射。[各预设的采样方式](../docs/path-integrator.md#采样预设)
