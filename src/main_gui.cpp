#include "app_options.h"
#include "gui/render_worker.h"

#include <nearlighter/io/image_io.h>
#include <nearlighter/io/scene_loader.h>

#include <imgui.h>
#include <backends/imgui_impl_glfw.h>
#include <backends/imgui_impl_opengl3.h>
#include <misc/cpp/imgui_stdlib.h>

#define GL_SILENCE_DEPRECATION
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
constexpr ImVec4 accent(0.36f, 0.87f, 0.75f, 1.0f);

// ==================================================
//  Display Texture
// ==================================================

class PreviewTexture {
public:
    PreviewTexture() {
        glGenTextures(1, &id_);
        glBindTexture(GL_TEXTURE_2D, id_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }

    PreviewTexture(const PreviewTexture&) = delete;
    PreviewTexture& operator=(const PreviewTexture&) = delete;
    ~PreviewTexture() { glDeleteTextures(1, &id_); }

    void upload(const Image& image, float exposure) {
        const float scale = std::exp2(exposure);
        pixels_.resize(image.pixels().size() * 4);
        auto out = pixels_.begin();
        for (const Color& pixel : image.pixels()) {
            for (int c = 0; c < 3; ++c) {
                *out++ = static_cast<unsigned char>(encodeDisplayChannel(pixel[c] * scale));
            }
            *out++ = 255;
        }

        glBindTexture(GL_TEXTURE_2D, id_);
        if (width_ != image.width() || height_ != image.height()) {
            width_ = image.width();
            height_ = image.height();
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width_, height_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        }
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, pixels_.data());
    }

    void draw(float zoom) const {
        const ImVec2 available = ImGui::GetContentRegionAvail();
        const float fit = std::min(available.x / width_, available.y / height_);
        const ImVec2 size(width_ * fit * zoom, height_ * fit * zoom);
        ImGui::SetCursorPos(ImVec2(std::max(0.0f, (available.x - size.x) * 0.5f),
                                  std::max(0.0f, (available.y - size.y) * 0.5f)));
        ImGui::Image(static_cast<ImTextureID>(id_), size);
    }

private:
    GLuint id_ = 0;
    int width_ = 0;
    int height_ = 0;
    std::vector<unsigned char> pixels_;
};


// ==================================================
//  Interactive Rendering
// ==================================================

class Viewer {
public:
    Viewer(fs::path executable, const std::string& initial_scene);

    void draw();

private:
    void loadScene(const std::string& path);
    void stop();
    void restart();
    void save(bool linear);
    void drawControls();
    void drawPreview();
    void drawStats() const;
    const char* status() const;

    fs::path executable_;
    std::vector<std::string> scene_names_;
    std::string scene_path_;
    std::string output_ = "render";
    std::string message_;
    std::shared_ptr<const Scene> scene_;
    RenderSettings settings_;
    gui::RenderControls controls_;
    bool continuous_ = true;
    float exposure_ = 0.0f;
    float zoom_ = 1.0f;
    PreviewTexture texture_;
    std::shared_ptr<const gui::Preview> preview_;
    std::unique_ptr<gui::RenderWorker> worker_;
};

Viewer::Viewer(fs::path executable, const std::string& initial_scene)
    : executable_(std::move(executable)) {
    const auto directory = app::sceneDirectory(executable_);
    if (fs::is_directory(directory)) {
        for (const auto& entry : fs::directory_iterator(directory)) {
            if (entry.path().extension() == ".json") scene_names_.push_back(entry.path().stem().string());
        }
        std::sort(scene_names_.begin(), scene_names_.end());
    }
    loadScene(initial_scene);
}

void Viewer::loadScene(const std::string& path) {
    try {
        auto scene = std::make_shared<Scene>(SceneLoader().load(app::resolveScenePath(path, executable_)));
        scene_path_ = path;
        scene_ = std::move(scene);
        settings_ = scene_->defaultRenderSettings();
        settings_.aovs = FilmAOV::All;
        restart();
    } catch (const std::exception& error) {
        message_ = error.what();
    }
}

void Viewer::stop() {
    worker_.reset();
    // A layer change may still be pending. Keep the last displayed image exportable.
    if (preview_) controls_.layer = preview_->layer;
}

void Viewer::restart() {
    // Join the previous worker before accepting any snapshots from the new job.
    worker_.reset();
    preview_.reset();
    message_.clear();
    if (!scene_) return;
    controls_.paused = false;
    controls_.target_spp = continuous_ ? 0 : settings_.samples_per_pixel;
    GLint max_size = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_size);
    if (settings_.image_width > max_size || settings_.image_height > max_size) {
        message_ = "Resolution exceeds the OpenGL texture limit.";
        return;
    }
    try {
        worker_ = std::make_unique<gui::RenderWorker>(scene_, settings_, controls_);
    } catch (const std::exception& error) {
        message_ = error.what();
    }
}

const char* Viewer::status() const {
    if (!worker_) return "Stopped";
    if (controls_.paused) return "Paused";
    if (!preview_) return "Preparing";
    if (!continuous_ && preview_->spp >= controls_.target_spp) return "Complete";
    return "Rendering";
}

void Viewer::save(bool linear) {
    try {
        fs::path path(output_);
        if (path.extension() == ".pfm" || path.extension() == ".ppm") path.replace_extension();
        path += linear ? ".pfm" : ".ppm";
        const auto& image = preview_->image;
        if (linear) {
            PFMWriter(path).write(image);
        } else {
            PPMWriter writer(path, image.width(), image.height());
            writer.write(image);
            writer.finish();
        }
        message_ = "Saved " + path.string();
    } catch (const std::exception& error) {
        message_ = error.what();
    }
}

void Viewer::drawControls() {
    ImGui::SeparatorText("Scene");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##preset", scene_ ? scene_->name().c_str() : "Choose a preset")) {
        for (const auto& name : scene_names_) {
            if (ImGui::Selectable(name.c_str(), name == scene_path_)) loadScene(name);
        }
        ImGui::EndCombo();
    }
    ImGui::SetNextItemWidth(-68);
    const bool load = ImGui::InputTextWithHint("##path", "Scene name or JSON path", &scene_path_,
                                               ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Load", ImVec2(-1, 0)) || load) loadScene(scene_path_);

    ImGui::Spacing();
    ImGui::SeparatorText("Path tracing");
    ImGui::BeginDisabled(!scene_);
    ImGui::PushItemWidth(176);
    auto& path = settings_.path;
    if (ImGui::BeginCombo("Sampling", app::samplingName(path.sampling))) {
        for (const auto& preset : app::sampling_presets) {
            if (ImGui::Selectable(preset.name, preset.mode == path.sampling) &&
                preset.mode != path.sampling) {
                path.sampling = preset.mode;
                restart();
            }
        }
        ImGui::EndCombo();
    }

    // Commit edits on Enter or focus loss so a partially typed value never starts a job.
    int size[] = {settings_.image_width, settings_.image_height};
    if (ImGui::InputInt2("Resolution", size)) {
        settings_.image_width = std::max(1, size[0]);
        settings_.image_height = std::max(1, size[1]);
        restart();
    }
    if (ImGui::InputInt("Max depth", &path.max_depth, 0)) {
        path.max_depth = std::max(1, path.max_depth);
        restart();
    }
    if (ImGui::InputInt("RR start", &path.russian_roulette_start_depth, 0)) {
        path.russian_roulette_start_depth = std::max(0, path.russian_roulette_start_depth);
        restart();
    }
    ImGui::SetItemTooltip("Russian roulette start depth. Zero disables it.");
    if (ImGui::InputScalar("Seed", ImGuiDataType_U64, &settings_.seed)) restart();

    ImGui::Spacing();
    ImGui::SeparatorText("Sampling budget");
    ImGui::Checkbox("Continuous", &continuous_);
    ImGui::BeginDisabled(continuous_);
    ImGui::InputInt("Target SPP", &settings_.samples_per_pixel, 0);
    ImGui::EndDisabled();
    settings_.samples_per_pixel = std::max(1, settings_.samples_per_pixel);
    controls_.target_spp = continuous_ ? 0 : settings_.samples_per_pixel;
    ImGui::PopItemWidth();

    const float width = (ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().ItemSpacing.x) / 3;
    ImGui::BeginDisabled(!worker_);
    if (ImGui::Button(controls_.paused ? "Resume" : "Pause", ImVec2(width, 0))) {
        controls_.paused = !controls_.paused;
    }
    ImGui::SameLine();
    if (ImGui::Button("Stop", ImVec2(width, 0))) stop();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Restart", ImVec2(-1, 0))) restart();
    ImGui::EndDisabled();

    ImGui::Spacing();
    ImGui::SeparatorText("Statistics");
    drawStats();
    ImGui::Spacing();
    ImGui::SeparatorText("Export layer");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##output", "Output path without extension", &output_);
    ImGui::BeginDisabled(output_.empty() || !preview_ || preview_->layer != controls_.layer);
    if (ImGui::Button("Save PPM", ImVec2((ImGui::GetContentRegionAvail().x - 8) / 2, 0))) save(false);
    ImGui::SameLine();
    if (ImGui::Button("Save PFM", ImVec2(-1, 0))) save(true);
    ImGui::EndDisabled();
    ImGui::TextDisabled("Exposure affects the preview only.");
}

void Viewer::drawStats() const {
    const RenderStats stats = preview_ ? preview_->stats : RenderStats{};
    const auto& count = stats.counters;
    ImGui::Text("Integration      %.2f s", stats.integration_time.count());
    ImGui::Text("Samples / s      %.0f", stats.samplesPerSecond());
    ImGui::Text("Mean path        %.2f", stats.meanPathLength());
    ImGui::Text("Camera rays      %" PRIu64, count.camera_rays);
    ImGui::Text("Continuation     %" PRIu64, count.continuation_rays);
    ImGui::Text("Shadow rays      %" PRIu64, count.shadow_rays);
}

void Viewer::drawPreview() {
    static constexpr FilmAOV layers[] = {FilmAOV::Beauty, FilmAOV::Emission, FilmAOV::Direct,
                                         FilmAOV::Indirect, FilmAOV::Variance, FilmAOV::StandardError};
    static constexpr const char* names[] = {"Beauty", "Emission", "Direct", "Indirect", "Variance",
                                            "Standard Error"};
    static_assert(IM_ARRAYSIZE(names) == IM_ARRAYSIZE(layers));
    int layer = static_cast<int>(std::find(std::begin(layers), std::end(layers), controls_.layer) - layers);
    ImGui::BeginDisabled(!worker_);
    ImGui::SetNextItemWidth(176);
    if (ImGui::Combo("##layer", &layer, names, IM_ARRAYSIZE(names))) controls_.layer = layers[layer];
    if (controls_.layer == FilmAOV::StandardError) {
        ImGui::SetItemTooltip("Standard error of mean luminance. Brighter pixels have more noise.\n"
                              "Pixels with fewer than two samples are shown in black.");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(124);
    bool upload = ImGui::SliderFloat("EV", &exposure_, -5.0f, 5.0f, "%+.1f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    ImGui::SliderFloat("##zoom", &zoom_, 0.25f, 4.0f, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    if (ImGui::Button("Fit")) zoom_ = 1.0f;

    if (worker_) {
        try {
            auto latest = worker_->update(controls_);
            if (latest && latest->layer == controls_.layer && latest != preview_) {
                preview_ = std::move(latest);
                upload = true;
            }
        } catch (const std::exception& error) {
            stop();
            message_ = error.what();
        }
    }
    if (preview_ && upload) texture_.upload(preview_->image, exposure_);

    if (!message_.empty()) {
        ImGui::TextWrapped("%s", message_.c_str());
    }
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.045f, 0.053f, 0.064f, 1));
    const float footer = ImGui::GetTextLineHeightWithSpacing() + 16.0f;
    ImGui::BeginChild("Canvas", ImVec2(0, -footer), 0, ImGuiWindowFlags_HorizontalScrollbar);
    if (preview_ && preview_->layer == controls_.layer) texture_.draw(zoom_);
    ImGui::EndChild();
    ImGui::PopStyleColor();

    float progress = 0.0f;
    ImGui::TextColored(accent, "%s", status());
    if (preview_) {
        const auto& frame = *preview_;
        ImGui::SameLine();
        ImGui::Text("  %" PRIu64 " SPP   + %d / %d rows     %d x %d",
                    frame.spp, frame.rows, frame.image.height(), frame.image.width(), frame.image.height());
        progress = static_cast<float>(frame.rows) / frame.image.height();
        if (controls_.target_spp) {
            progress = std::min(1.0f, (frame.spp + progress) / controls_.target_spp);
        }
    }
    ImGui::ProgressBar(progress, ImVec2(-1, 7), "");
}

void Viewer::draw() {
    const auto* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::Begin("Nearlighter", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                           ImGuiWindowFlags_NoSavedSettings);
    ImGui::BeginChild("Preview", ImVec2(-340, 0));
    drawPreview();
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("Inspector", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::TextColored(accent, "NEARLIGHTER");
    ImGui::SameLine();
    ImGui::TextDisabled("  /  CPU path tracer");
    drawControls();
    ImGui::EndChild();
    ImGui::End();
}


// ==================================================
//  GLFW and Dear ImGui
// ==================================================

void configureStyle() {
    ImGui::StyleColorsDark();
    auto& style = ImGui::GetStyle();
    style.FontSizeBase = 16;
    style.WindowPadding = ImVec2(14, 14);
    style.FramePadding = ImVec2(8, 5);
    style.ItemSpacing = ImVec2(8, 7);
    style.FrameRounding = 4;
    style.ChildRounding = 6;
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.07f, 0.08f, 0.10f, 1);
    style.Colors[ImGuiCol_ChildBg] = ImVec4(0.10f, 0.12f, 0.15f, 1);
    style.Colors[ImGuiCol_FrameBg] = ImVec4(0.16f, 0.20f, 0.24f, 1);
    style.Colors[ImGuiCol_Button] = ImVec4(0.15f, 0.32f, 0.34f, 1);
    style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.18f, 0.42f, 0.43f, 1);
    style.Colors[ImGuiCol_CheckMark] = accent;
    style.Colors[ImGuiCol_SliderGrab] = accent;
    style.Colors[ImGuiCol_PlotHistogram] = accent;
}

void runViewer(GLFWwindow* window, const char* executable, const std::string& scene) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::GetIO().IniFilename = nullptr;
    configureStyle();
    if (!ImGui_ImplGlfw_InitForOpenGL(window, true) || !ImGui_ImplOpenGL3_Init("#version 330 core")) {
        throw std::runtime_error("Failed to initialize Dear ImGui backends");
    }

    Viewer viewer(executable, scene);
    while (!glfwWindowShouldClose(window)) {
        if (glfwGetWindowAttrib(window, GLFW_ICONIFIED)) {
            glfwWaitEventsTimeout(0.1);
            continue;
        }
        // Limit idle CPU use on displays without a blocking swap interval.
        glfwWaitEventsTimeout(1.0 / 60.0);
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        viewer.draw();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape) && !ImGui::GetIO().WantTextInput &&
            !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) {
            glfwSetWindowShouldClose(window, GLFW_TRUE);
        }
        ImGui::Render();
        int width, height;
        glfwGetFramebufferSize(window, &width, &height);
        glViewport(0, 0, width, height);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }
}

}  // namespace

int main(int argc, char** argv) {
    std::string scene = "cornell_box_rtow";
    if (argc == 3 && std::string(argv[1]) == "--scene") {
        scene = argv[2];
    } else if (argc != 1) {
        std::cout << "Usage: Nearlighter-GUI [--scene NAME_OR_JSON]\n";
        return argc == 2 && std::string(argv[1]) == "--help" ? 0 : 1;
    }

    glfwSetErrorCallback([](int, const char* error) { std::cerr << "GLFW: " << error << '\n'; });
    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#endif
    auto* window = glfwCreateWindow(1200, 820, "Nearlighter-GUI", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        return 1;
    }
    glfwSetWindowSizeLimits(window, 900, 540, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    int result = 0;
    try {
        runViewer(window, argv[0], scene);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    if (ImGui::GetIO().BackendRendererUserData) ImGui_ImplOpenGL3_Shutdown();
    if (ImGui::GetIO().BackendPlatformUserData) ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return result;
}
