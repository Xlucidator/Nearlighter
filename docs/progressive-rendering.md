# 渐进渲染与 GUI

按[构建说明](../README.md#构建方式)编译后，运行 `./build/release/Nearlighter-GUI`。默认采样策略是 `direct-mis`。先观察左下角的 SPP，再按 **Pause**。例如 `3 SPP + 40 / 400 rows` 表示整幅图都至少有 3 个样本，顶部 40 行每像素已经有 4 个。按 **Resume** 后会从第 41 行接着计算。连续模式下进度条表示当前这一轮，指定目标时表示总进度。

## 从 C++ 使用渐进接口

下面的例子在仓库根目录运行。它只需要 [SDK](../include/nearlighter/nearlighter.h)，没有窗口依赖。

```cpp
#include <nearlighter/nearlighter.h>

int main() {
    const Scene scene = SceneLoader().load("assets/scenes/cornell_box_rtow.json");
    auto settings = scene.defaultRenderSettings();
    settings.image_width = settings.image_height = 128;
    settings.path.sampling = PathSamplingMode::DirectMIS;
    settings.aovs = FilmAOV::All;

    auto session = Renderer(settings).start(scene);
    session.renderPass(4);
    session.renderPass();
    PFMWriter("one.pfm").write(session.film().beauty());

    while (session.completedSPP() < 16) {
        session.renderPass(4);
    }
    PFMWriter("sixteen.pfm").write(session.film().beauty());
}
```

1. [`Renderer::start`](../src/nearlighter/render/renderer.cpp) 校验场景兼容性，按分辨率准备相机，建立选灯器，分配 Film。返回的 [`RenderSession`](../include/nearlighter/render/renderer.h) 保存这些对象、渲染参数副本、积分器和统计。外部的 `Renderer` 可以销毁。会话借用场景，调用者要保证场景在此期间存活、位置固定、内容不变。
2. 第一次调用 `renderPass(4)` 完成 4 行。第二次不传参数，补齐剩余 124 行，到轮末就返回。此时正好 1 SPP。每次调用最多完成当前一轮，参数必须为正。
3. 接下来的循环每次最多推进 4 行，到 16 SPP 退出。暂停就是暂时停止调用，原有样本一直保存在 Film 内。同步接口使用 `settings.samples_per_pixel` 作为每像素预算，渐进接口由调用者控制停止时机。构造 Renderer 时配置的 SPP 仍需为正。
4. `film()` 和 `stats()` 返回当前会话的只读引用，下一批采样时内容会变。应在同一线程的两次调用之间读取，跨线程展示或保留历史图像时要复制所需数据。

## 为什么分批渲染能得到相同的图像

同步入口和渐进入口共用 [`PathIntegrator::renderRow`](../src/nearlighter/render/path_integrator.cpp#L99)，它接收行号、首样本序号和每像素样本数。以一张两行的图和目标 3 SPP 为例，下表中括号内是各像素使用的样本序号。

| 入口 | 执行顺序 | 每次交付的内容 |
| --- | --- | --- |
| `Renderer::render` | 第 1 行 [0, 1, 2] → 第 2 行 [0, 1, 2] | 一整行的最终像素，CLI 可以按行写 PPM |
| `RenderSession::renderPass` | 两行 [0] → 两行 [1] → 两行 [2] | 逐轮改进的全图，可以在轮内分批返回 |

每条路径使用 `derivePathSeed(seed, x, y, sample_index)` 创建自己的随机序列。第 0 轮和第 1 轮的同一像素会用不同的样本。切换调度时，同一像素仍按 0、1、2 的顺序累加，其他像素的执行先后不影响它。固定构建、场景和参数后，可以在完整轮次逐像素精确比较两种结果。序号用完 32 位范围时会抛出异常，防止回绕到第 0 个样本。

[`Film::addSample`](../src/nearlighter/render/film.cpp) 为每个像素分别保存样本数和线性 RGB 累积值。若样本为 $L_i$，显示前的均值为 $\bar L_n = (\sum_{i=0}^{n-1} L_i) / n$。例如两轮之间顶部有 4 个样本的像素除以 4，其余像素除以 3。曝光和 gamma 都在均值之后处理。

每批只在整行边界返回。假设图宽为 $W$、高为 $H$，累计路径样本数为 $N$，那么累计行数是 $N/W$。将它除以 $H$ 的整数商就是 `completedSPP()`，余数就是 `completedRows()`。计数与图像共用同一个进度来源。

## 如何判断收敛情况

**Variance** 按 R、G、B 分别显示同一像素上各条路径的 Beauty 样本方差。红色说明 R 分量波动较大。随着采样增加，这些方差通常逐渐稳定，图像可以一直很亮。

**Standard Error** 用灰度表示当前亮度均值的标准误差。对每条路径先计算线性亮度 $Y_i = 0.2126 R_i + 0.7152 G_i + 0.0722 B_i$，再用 Welford 方法累计亮度离差平方和。这样保留了各通道之间的相关性。按像素各自的样本数 $n$ 计算

$$
\mathrm{SE}(\bar Y) = \sqrt{\frac{\sum_{i=1}^{n}(Y_i - \bar Y)^2}{n(n-1)}}.
$$

固定曝光时，越亮的区域估计的随机误差越大。独立采样且样本方差稳定时，SPP 增加到四倍，标准误差通常减半。两种统计图层在样本不足两个时都用黑色占位。尚未采到的稀有光路和系统性偏差可能无法从图中看出。

SDK 可单独启用 `FilmAOV::StandardError`，用 `film.standardError()` 读取。三个通道保存同一个标量。GUI 切换图层时沿用已有样本，导出 PFM 可读取未经曝光和 gamma 处理的原值。

## 窗口与工作线程

```mermaid
flowchart LR
    UI["主线程 · Viewer"] -->|暂停、目标 SPP、图层| Worker["工作线程 · RenderWorker"]
    Worker -->|每批最多 4 行| Session["RenderSession 与 Film"]
    Session -->|复制单个图层和统计| Frame["只读 Preview"]
    Frame --> UI
    UI -->|曝光和 gamma| GL["OpenGL 纹理与 ImGui"]
    UI -->|所选图层的线性像素| File["PPM 或 PFM"]
```

[`RenderWorker`](../src/gui/render_worker.cpp) 持有场景的共享引用，独占会话。每批采样完成后检查控制量。积分和复制图像时释放互斥锁，发布时只替换最新快照指针。通常每隔约 100 毫秒发布一次，暂停、达到目标和切换图层时及时发布。快照包含同一采样边界的图像、完整 SPP、额外行数和计数。界面忙时可以跳过旧快照，Film 中的样本仍然全部保留。

暂停或达到目标后，线程在条件变量上等待。提高目标、切换图层或恢复渲染都会唤醒线程。停止、重启和关闭窗口时先通知线程退出并等待它结束。新任务从新的 Film 开始，旧任务没有机会把画面发到新任务中。后台异常会传回界面。

| 操作 | 对现有样本的影响 |
| --- | --- |
| **Load** 或选择预设 | 成功后采用新场景的默认设置并重启。解析失败时保留原任务 |
| **Sampling**、分辨率、最大深度、**RR start**、种子、**Restart** | 清空累积，从样本 0 开始。轮盘起始深度为 0 时关闭轮盘 |
| **Continuous**、**Target SPP** | 目标 0 在内部表示连续采样。调低至当前进度以下不会回退。如需精确的低 SPP 图，设置目标后点 **Restart** |
| **Pause / Resume** | 保留会话，可以在一轮中间暂停，继续时接着当前进度 |
| **Stop** | 结束线程并释放会话，保留最后显示的快照供缩放和导出 |
| 图层、曝光、缩放、**Fit** | 保留所有样本。GUI 初始化时已分配全部图层 |

## 显示、保存和读数

[`src/main_gui.cpp`](../src/main_gui.cpp) 使用 GLFW 创建窗口和 OpenGL 3.3 Core 上下文。Dear ImGui 的 GLFW 后端处理输入，OpenGL 3 后端自带函数加载器并负责绘制控件和图像。应用用到的纹理和视口操作可以直接通过系统 OpenGL 接口调用，无需额外生成 GLAD。

- **显示**。仅收到新图像或改变 EV 时，`PreviewTexture::upload` 将线性像素乘以 $2^{EV}$，再调用 [`encodeDisplayChannel`](../src/nearlighter/io/image_io.cpp) 限幅、按 gamma 2.2 编码并量化到 8 位。尺寸变化才调用 `glTexImage2D` 分配空间，平时用 `glTexSubImage2D` 更新同一张 RGBA 纹理。缩放只改变 `ImGui::Image` 的绘制尺寸。
- **图层**。Beauty 是合成图。Emission、Direct、Indirect 分别表示到达发光端点前发生 0 次、1 次、至少 2 次散射的贡献。详细分类见[路径积分器](path-integrator.md#路径终止与输出)。Variance 和 Standard Error 都使用完整的 Beauty 样本。
- **保存**。导出所选图层当前快照。PPM 使用和 CLI 相同的默认显示编码，PFM 保存线性浮点数据。两者都忽略预览曝光和缩放。要导出同一个采样时刻的两种格式，请等到 **Complete** 或先 **Pause**。文件名可含目录，目标目录应已存在，同名文件会被覆盖。
- **统计**。`Integration` 是累计积分时间，暂停等待、场景加载、快照复制、绘制和导出均不计入。`Samples / s` 是累计相机样本数除以积分时间。`Mean path` 是每条路径的平均交互次数。后三项分别是相机射线、散射延续射线、阴影射线的累计条数。

当前只有一个 CPU 积分线程。4 行是一批工作的上限，单行耗时随场景和宽度变化。场景加载和文件写入在主线程执行，大型网格或高分辨率导出可能短暂阻塞窗口。全部图层也会增加内存开销。交互比较可先使用 128 或 256 像素宽的画面，正式测量使用固定参数的 [CLI 和评估脚本](../scripts/README.md)。
