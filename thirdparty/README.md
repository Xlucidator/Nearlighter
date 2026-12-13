# 第三方依赖

在项目根目录运行 `git submodule update --init --recursive`，检出父仓库记录的提交。用 `git submodule status` 核对本机版本。上游地址见 [.gitmodules](../.gitmodules)，目标定义见 [CMakeLists.txt](../CMakeLists.txt)。

| 子模块 | 固定提交 | 用途与接入方式 |
| --- | --- | --- |
| [stb](https://github.com/nothings/stb) | `31c1ad374564` | I/O 层用 `stb_image.h` 读取贴图。`stb` 是只提供头文件搜索路径的接口目标 |
| [argparse](https://github.com/p-ranav/argparse) | `3eda91b2e1ce` | CLI 参数解析，链接上游的 `argparse::argparse` |
| [nlohmann/json](https://github.com/nlohmann/json) | `3565f4022951` | I/O 层解析场景，链接上游的 `nlohmann_json::nlohmann_json` |
| [GLFW](https://github.com/glfw/glfw/tree/3.4) | `7b6aead9fb88` | GUI 的窗口、输入和 OpenGL 上下文，使用上游的 `glfw` 目标 |
| [Dear ImGui](https://github.com/ocornut/imgui/tree/v1.93.1) | `1ddd7ee13d12` | GUI 控件和图像预览，由本项目构建 `nearlighter_imgui` 静态库 |

GLFW 和 Dear ImGui 分别选用上游 `master` 历史中的发布标签 `3.4` 和 `v1.93.1`。子模块固定在表中的提交，构建时不会跟随分支更新。

`add_subdirectory` 会执行子目录的 `CMakeLists.txt`。GLFW、argparse 和 nlohmann/json 都提供该文件。这个版本的 Dear ImGui 根目录没有该文件，所以由 Nearlighter 用 `add_library` 选取核心源文件、`std::string` 适配及 GLFW 和 OpenGL 3 后端。OpenGL 3 后端内置了函数加载器。关闭 `NEARLIGHTER_BUILD_GUI` 后，这两个 GUI 子模块和系统 OpenGL 开发库都不参与构建。
