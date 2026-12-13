# Nearlighter

Nearlighter 是一个用 C++17 编写的 CPU 路径追踪渲染器。你可以在命令行渲染 JSON 场景，在图形界面中观察画面逐步收敛、比较采样策略，也可以将渲染器作为 C++ 库接入其他项目。

<img src="docs/nearlighter-gui-demo.png" alt="Nearlighter GUI 中的 Cornell 玻璃兔、采样设置与渲染统计" width="680">

## 功能特性

- **光照与材质**　支持漫反射、镜面反射、GGX 粗糙金属、玻璃折射和均匀介质散射，可渲染软阴影与间接光照。
- **几何与加速**　支持球体、四边形、长方体和三角形，可加载 OBJ 和 PLY 网格。场景和网格均使用 BVH 加速求交。
- **纹理与相机**　支持图像、棋盘格和 Perlin 噪声纹理，以及多样本抗锯齿、景深和运动模糊。
- **采样与预览**　提供四种路径采样模式。渐进渲染可暂停和继续，支持切换光照图层、查看样本方差与标准误差。

## 构建方式

### 环境依赖

- 使用 Git 获取源码和子模块。构建需要 CMake 3.20 或更高版本和支持 C++17 的编译器，内置预设使用 GNU Make。
- GUI 还需要 C 编译器、OpenGL 开发库和支持 OpenGL 3.3 Core 的图形环境。Linux 默认使用 X11，Ubuntu 可安装 `xorg-dev` 和 `libgl1-mesa-dev`。WSL 可使用 WSLg。
- 集成评估需要 Python 3，仅使用标准库。

### 克隆与构建

```bash
git clone --recurse-submodules https://github.com/Xlucidator/Nearlighter.git
cd Nearlighter
cmake --preset release
cmake --build --preset release --parallel 4
```

若克隆时未拉取子模块，在项目根目录执行 `git submodule update --init --recursive`。已包含完整 `thirdparty/` 的源码包可直接从 CMake 配置步骤开始。

上述命令在 `build/release/` 下生成 `Nearlighter-CLI` 和 `Nearlighter-GUI`，同时构建库与测试。调试时将两条 CMake 命令中的 `release` 换成 `debug`，产物位于 `build/debug/`。

- 仅构建一个程序时，在构建命令末尾加上 `--target cli` 或 `--target gui`。
- 没有图形开发库时，用 `cmake --preset release -DNEARLIGHTER_BUILD_GUI=OFF` 配置，再执行构建命令。

## 使用方式

以下命令均在项目根目录执行。CLI 和 GUI 默认使用 `direct-mis` 渲染 `cornell_box_rtow`。两者都可通过 `--scene` 指定[内置场景](assets/scenes/)的名称或 JSON 路径。读取当前目录下的文件时，使用 `--scene ./scene.json`。

### CLI 渲染

```bash
./build/release/Nearlighter-CLI --scene cornell_box_rtow \
    --width 256 --height 256 --spp 16 --sampling direct-mis \
    --output build/cornell.ppm --linear-output build/cornell.pfm
```

`--spp` 指定每像素样本数（SPP）。省略 `--output` 时，图像写入当前目录的 `out.ppm`。加上 `--linear-output` 可额外保存线性 RGB 浮点图像。运行 `./build/release/Nearlighter-CLI --help` 查看全部参数。

### GUI 渐进预览

```bash
./build/release/Nearlighter-GUI --scene cornell_bunny
```

- 在 **Scene** 中切换场景。默认连续采样，取消 **Continuous** 后可设置 **Target SPP**，达到目标时自动停止采样。
- 用 **Pause** 和 **Resume** 暂停与继续。切换图层会保留样本，修改采样模式或分辨率会重新渲染。
- 左上角可切换合成图、自发光、直接光、间接光、样本方差和标准误差。用 **Save PPM** 或 **Save PFM** 导出当前图层。

### 采样模式

CLI 使用 `--sampling` 选择模式，GUI 使用 **Sampling** 下拉菜单。

| 模式 | 采样策略 |
| --- | --- |
| `path-scattering` | 按材质或介质的散射分布选择下一方向 |
| `path-mixture` | 混合采样散射方向与场景指定的目标方向，未指定目标时仅按散射分布采样 |
| `direct-nee` | 显式采样光源，用阴影射线检查可见性 |
| `direct-mis`（默认） | 用多重重要性采样合并光源采样和散射采样得到的直接光估计 |

## 评估方式

### 单元测试

完整构建 Release 后，使用 CTest 运行[单元测试](tests/README.md)。

```bash
ctest --preset release
```

如果构建的是 Debug，使用 `ctest --preset debug`。

### 集成评估

首次运行时，先下载并校验 Cornell Box 和 Stanford Bunny 数据，生成参考图。后续评估可直接执行第二条命令。

```bash
python3 scripts/prepare_benchmark.py
python3 scripts/evaluate.py --suite benchmark
```

评估脚本默认构建 Release 并运行 CTest，然后将 Cornell Box 渲染结果与官方参考图比较，重复渲染 Stanford Bunny 三次以检查性能和重复性。每次运行的 `summary.json`、预览图和差值图保存在 `build/evaluation/runs/<run-id>/`。

`quick` 和 `full` 使用独立的回归参考图。准备步骤见[评估脚本说明](scripts/README.md#首次完整验证)，数据来源和比较方法见 [Benchmark 说明](benchmark/README.md)。

## 渲染示例

### Cornell Glass Bunny · 3000 SPP

[玻璃兔](assets/scenes/cornell_bunny.json)使用由 20,000 个三角形组成的封闭网格。直接光图层中可以看到兔子的剪影，折射细节主要出现在间接光图层。

<img src="docs/cornell_glass_bunny-spp3000.png" alt="Cornell Glass Bunny 的四个渲染图层" width="560">

### Final Scene · 1000 SPP

[综合场景](assets/scenes/final_scene.json)展示了图像纹理、运动模糊、玻璃折射和体积散射。右上方的白色球簇由 1,000 个小球组成。

![Final Scene 中的地球贴图、玻璃球和球簇](docs/final_scene-1000spp.png)

## 项目说明

### 项目结构

```text
include/nearlighter/  C++ 公开头文件
src/nearlighter/      渲染核心、场景加载与图像读写
src/main.cpp          CLI 入口
src/main_gui.cpp      GUI 入口与交互界面
src/gui/              后台渲染线程
assets/               示例场景、模型和纹理
benchmark/            基准场景与数据配置
scripts/              数据准备、参考图生成和评估脚本
tests/                CTest 测试用例
cmake/                CMake 辅助模块
thirdparty/           第三方库子模块
docs/                 项目文档与示例图片
```

在其他 CMake 项目中，用 `add_subdirectory` 引入 Nearlighter，链接 `Nearlighter::Nearlighter` 并包含 `<nearlighter/nearlighter.h>`。也可按需使用 [core.h](include/nearlighter/core.h) 和 [io.h](include/nearlighter/io.h)。

### 项目文档

- [渐进渲染与 GUI](docs/progressive-rendering.md) · [路径积分器](docs/path-integrator.md)
- [几何求交与 BVH](docs/hit-calculation.md) · [命中、材质与介质](docs/hit-material-medium.md) · [材质与采样接口](docs/material-sampling.md)
- [VS Code 构建配置](docs/vscode-cmake.md) · [第三方依赖](thirdparty/README.md) · [渲染实现笔记](docs/note.md)

## 参考资料

- [Ray Tracing in One Weekend 系列](https://github.com/RayTracing/raytracing.github.io) · 路径追踪基础框架与示例场景
- [GAMES101](https://games-cn.org/intro-graphics/) · 光线追踪与蒙特卡洛积分
- [Physically Based Rendering 第 4 版](https://pbr-book.org/4ed/Light_Transport_I_Surface_Reflection/A_Better_Path_Tracer) · 直接光估计与多重重要性采样
- [Cornell University, Program of Computer Graphics](https://bowers.cornell.edu/computer-graphics/data) · Cornell Box 场景数据与参考图
- [Stanford University Computer Graphics Laboratory](https://graphics.stanford.edu/data/3Dscanrep/) · Greg Turk 与 Marc Levoy 的 Bunny 原始扫描
- [Morgan McGuire, Computer Graphics Archive（2017 年 7 月）](https://casual-effects.com/data/) · 封闭版 Bunny 网格，详见[模型来源与使用条件](benchmark/README.md#stanford-bunny)
