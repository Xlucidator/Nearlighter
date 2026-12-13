# Nearlighter

Nearlighter 是一个用于学习与实验的 CPU 路径追踪渲染器，基础框架参考 [Ray Tracing in One Weekend 系列](https://github.com/RayTracing/raytracing.github.io)。项目支持通过 JSON 加载场景，也可以作为 C++ 库使用。

## 功能特性

- 路径追踪与 BVH 加速，支持散射采样、混合采样、光源采样和 MIS
- 球体、四边形、三角形与网格，支持对象组合及实例变换
- 漫反射、GGX 金属、理想电介质、自发光表面与均匀介质
- 区域光源、常量环境光，以及各向同性介质散射
- 纯色、棋盘格、图像与 Perlin 噪声纹理
- 多样本抗锯齿、景深与运动模糊
- PPM 图像与线性 PFM 输出，支持分层输出（AOV）、采样方差、亮度均值标准误差和渲染统计
- 可续算的渐进渲染接口与可选的桌面预览，支持暂停、调整采样目标和切换图层

## 依赖与构建

### 环境需求

- CMake 3.20 或更高版本
- 支持 C++17 的编译器
- Git，用于获取第三方依赖
- GNU Make，供内置 CMake preset 使用

GUI 需要 C 编译器和 OpenGL 开发库，运行时需要能创建 OpenGL 3.3 Core 上下文的图形环境。GLFW 3.4 和 Dear ImGui 1.93.1 随 Git 子模块提供。Linux 默认使用 X11，Ubuntu 可安装 `xorg-dev` 和 `libgl1-mesa-dev` 补齐开发依赖。在 WSL 下可使用 WSLg。

评估脚本额外需要 Python 3。克隆项目后，在项目根目录初始化依赖：

```bash
git submodule update --init --recursive
```

### 构建方式

以下命令均从项目根目录执行。`release` 和 `debug` 两个 preset 默认同时构建 `Nearlighter-CLI`、`Nearlighter-GUI`、库与测试。两个程序共用各自配置目录内的 `assets/`。评估脚本使用 Release 版 CLI，结果写入 `build/evaluation/`。

Release 用于正常渲染和性能评估，输出位于 `build/release/`。

```bash
cmake --preset release
cmake --build --preset release
```

Debug 用于开发和错误检查，输出位于 `build/debug/`。

```bash
cmake --preset debug
cmake --build --preset debug
```

如需其他构建工具，可通过 `CMakeUserPresets.json` 定义本地 preset。VS Code 配置见 [CMake Preset 使用说明](docs/vscode-cmake.md)。

### 单独构建一个程序

配置后可用 `--target` 选择构建目标。以下两行按需选择，调试时把 `release` 换为 `debug`。

```bash
cmake --build --preset release --target gui --parallel 4
cmake --build --preset release --target cli --parallel 4
```

在 `build/release/` 内也可直接运行 `make gui` 或 `make cli`。要运行全部 CTest，先执行一次不带 `--target` 的完整构建。

没有图形开发依赖时，执行 `cmake --preset release -DNEARLIGHTER_BUILD_GUI=OFF` 跳过图形依赖检查，随后按需构建 CLI。再次执行 `cmake --preset release` 即可恢复双版本配置。通过 `add_subdirectory` 接入 SDK 时 GUI 默认关闭。

## 使用方式

### 命令行渲染

默认渲染 Cornell Box，在终端显示进度，并输出到当前目录的 `out.ppm`：

```bash
./build/release/Nearlighter-CLI
```

使用内置场景名称，或指定场景 JSON 路径：

```bash
./build/release/Nearlighter-CLI --scene earth
./build/release/Nearlighter-CLI --scene experiments/test.json
```

内置名称可省略 `.json`；包含目录的相对路径以当前工作目录为基准，也支持绝对路径。内置场景包括：

```text
bouncing_spheres   checker_spheres  earth          perlin_sphere
quads              simple_light     cornell_box_rtow
cornell_smoke      final_scene      cornell_ball    cornell_bunny
```

覆盖分辨率、每像素样本数和输出路径；需要线性图像时增加 `--linear-output`：

```bash
./build/release/Nearlighter-CLI --scene cornell_box_rtow \
    --width 400 --height 400 --spp 64 --max-depth 25 \
    --output out.ppm --linear-output out.pfm
./build/release/Nearlighter-CLI --help
```

通过 `--sampling` 选择采样策略。四种预设都支持表面与均匀介质散射。

| 参数 | 策略 |
|---|---|
| `path-scattering` | 按材质散射分布延续路径 |
| `path-mixture` | 混合材质散射与场景指定的目标方向 |
| `direct-nee` | 显式采灯估计直接光，按材质散射分布延续路径 |
| `direct-mis`（默认） | 用 MIS 合并光源采样与材质散射采样对直接光的估计 |

`path-mixture` 在场景没有指定目标时使用材质散射分布。

### 渐进预览

```bash
./build/release/Nearlighter-GUI
./build/release/Nearlighter-GUI --scene cornell_ball
./build/release/Nearlighter-GUI --scene cornell_bunny
```

`Nearlighter-GUI` 默认使用 `direct-mis` 连续采样 Cornell Box。可用 `--scene` 打开其他场景，也可以在右侧选择预设或输入 JSON 路径后点击 **Load**。切换采样策略、修改分辨率、最大深度、轮盘起始深度或种子会重新开始采样。

- **Pause / Resume** 保留已有样本。**Stop** 释放任务，保留最后一张预览。**Restart** 从零开始。
- 取消 **Continuous** 后按 **Target SPP** 停止。提高目标会接着采样，降低目标保留已有样本。要精确比较 1、4、16 SPP，可先设为 1 并点 **Restart**，然后逐次提高目标。
- 左上角可选择合成图、自发光、直接光、间接光、RGB 方差和亮度均值标准误差。**Standard Error** 越亮，估计的随机误差越大。少于两个样本的像素暂时显示黑色。曝光 EV 和缩放只影响显示。
- **Save PPM** 与 **Save PFM** 保存所选图层，默认写入当前目录的 `render.ppm` 和 `render.pfm`，同名文件会被覆盖。

详见 [渐进渲染接口、线程分工与显示流程](docs/progressive-rendering.md)。

### C++ 库接入

在调用方的 CMake 中添加源码目录并链接 SDK：

```cmake
add_subdirectory(path/to/Nearlighter nearlighter)
add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE Nearlighter::Nearlighter)
```

对应的 C++ 入口：

```cpp
#include <nearlighter/nearlighter.h>
```

仅需场景构造与渲染时，可链接 `nearlighter_core` 并包含 `<nearlighter/core.h>`。需要场景、图像等 I/O 时，可链接 `nearlighter_io` 并包含 `<nearlighter/io.h>`。

## 测试评估

### 单元测试

构建完成后，通过对应 preset 运行测试：

```bash
ctest --preset debug
ctest --preset release
```

测试覆盖说明见 [tests/README.md](tests/README.md)。

### 集成评估

评估脚本默认构建 Release、运行测试，再渲染固定场景并与参考图像比较，生成误差与性能报告。

首次运行前，请按 [完整验证指南](scripts/README.md#首次完整验证) 准备参考图像。`prepare_benchmark.py` 只准备 benchmark；quick 和 full 的参考图像需要分别通过 `generate_reference.py` 生成。

```bash
python3 scripts/evaluate.py --suite quick
python3 scripts/evaluate.py --suite full
python3 scripts/evaluate.py --suite benchmark
```

`quick` 用于日常快速检查，`full` 用于较高分辨率检查，`benchmark` 包含官方 Cornell 参考图像与 Stanford Bunny 网格场景。Bunny 已改用封闭模型。若本机只有旧版数据，先运行 `python3 scripts/prepare_benchmark.py`，脚本会单独生成 v2 参考图。

参考图像位于 `benchmark/references/`，每次评估的图像、日志和报告写入 `build/evaluation/runs/`。详细选项见 [脚本说明](scripts/README.md)，数据来源与适配限制见 [Benchmark 说明](benchmark/README.md)。

## 渲染示例

Cornell Box

![Cornell Box](./docs/figs/optim/cb_spp64_md25_400-3_mix_sampling.png)

运动球体

![运动球体](./docs/figs/blur-bouncingballs.png)

## 项目结构

```
.
├── include/nearlighter/  # 项目公开头文件，按功能模块组织
├── src/                  # 库实现、CLI 和 GUI 入口、预览线程
├── thirdparty/           # 第三方库子模块及接入说明
├── assets/               # 运行时场景、纹理与模型资源
├── benchmark/            # 测评数据与固定 reference
├── cmake/                # 项目 CMake 辅助模块
├── scripts/              # 构建、reference 生成与集成评估脚本
├── tests/                # 确定性 C++ 测试
└── docs/                 # 实现笔记与渲染结果
```

## 项目文档

- [脚本与 evaluation 说明](scripts/README.md)
- [Benchmark 数据与场景说明](benchmark/README.md)
- [单元测试说明](tests/README.md)
- [VS Code CMake Preset 配置](docs/vscode-cmake.md)
- [命中、材质、介质与渲染流程](docs/hit-material-medium.md)
- [路径积分器](docs/path-integrator.md)
- [渐进渲染与 GUI](docs/progressive-rendering.md)
- [第三方依赖与构建目标](thirdparty/README.md)
- [材质与采样接口](docs/material-sampling.md)
- [渲染实现笔记](docs/note.md)
- [几何求交笔记](docs/hit-calculation.md)

## 参考资料

- [Ray Tracing in One Weekend 系列](https://github.com/RayTracing/raytracing.github.io)
- [GAMES101 课程](https://games-cn.org/intro-graphics/)
- [STB 图像库](https://github.com/nothings/stb)
- [argparse](https://github.com/p-ranav/argparse)
- [JSON for Modern C++](https://github.com/nlohmann/json)
- [Dear ImGui](https://github.com/ocornut/imgui) 和 [GLFW](https://github.com/glfw/glfw)
- Stanford Bunny 由 Greg Turk 和 Marc Levoy 扫描，原始数据来自 [Stanford University Computer Graphics Laboratory](https://graphics.stanford.edu/data/3Dscanrep/)。玻璃兔和 benchmark 均基于 [Morgan McGuire, Computer Graphics Archive, July 2017](https://casual-effects.com/data/) 的封闭版本，分别使用 20000 和 144042 个三角形。详见[模型处理与使用条件](benchmark/README.md#stanford-bunny)。
