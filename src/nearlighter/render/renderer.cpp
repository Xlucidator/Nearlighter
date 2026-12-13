#include <nearlighter/render/renderer.h>

#include <nearlighter/render/render_context.h>
#include <nearlighter/scene/scene.h>

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

Renderer::Renderer(RenderSettings settings) : settings_(settings) {
    if (settings_.image_width <= 0 || settings_.image_height <= 0) {
        throw std::invalid_argument("Render image dimensions must be positive");
    }
    if (settings_.samples_per_pixel <= 0) {
        throw std::invalid_argument("Render samples per pixel must be positive");
    }
    // Validate algorithm settings even before a Scene is supplied.
    (void)PathIntegrator(settings_.path);
}

RenderSession Renderer::start(const Scene& scene) const {
    using Clock = std::chrono::steady_clock;
    const auto preparation_start = Clock::now();

    PathIntegrator::validateScene(scene, settings_.path);

    const auto camera_start = Clock::now();
    const auto camera = scene.camera().prepare(settings_.image_width,
                                               settings_.image_height);
    const auto camera_end = Clock::now();
    LightSampler light_sampler(scene.lights());
    const auto light_sampler_end = Clock::now();

    const auto film_start = Clock::now();
    Film film(settings_.image_width, settings_.image_height, settings_.aovs);
    const auto film_end = Clock::now();

    RenderStats stats;
    stats.camera_preparation_time = camera_end - camera_start;
    stats.light_sampler_preparation_time = light_sampler_end - camera_end;
    stats.film_allocation_time = film_end - film_start;
    stats.preparation_time = film_end - preparation_start;
    return RenderSession(scene, settings_, camera, std::move(light_sampler), std::move(film), stats);
}

RenderResult Renderer::render(const Scene& scene, RenderProgressCallback progress_callback) const {
    auto session = start(scene);
    const RenderContext context(scene, settings_, session.camera_, session.lights_);
    const auto start_time = std::chrono::steady_clock::now();
    const IntegrationResult integration =
        session.integrator_.render(context, session.film_, std::move(progress_callback));
    session.stats_.integration_time =
        std::chrono::steady_clock::now() - start_time - integration.callback_time;
    session.stats_.counters = integration.counters;
    return RenderResult{std::move(session.film_), session.stats_};
}

RenderSession::RenderSession(const Scene& scene, RenderSettings settings, Camera::Prepared camera,
                             LightSampler lights, Film film, RenderStats stats)
    : scene_(scene), settings_(settings), camera_(camera), lights_(std::move(lights)),
      integrator_(settings.path), film_(std::move(film)), stats_(stats) {}

std::uint64_t RenderSession::completedSPP() const {
    return stats_.counters.sample_count / film_.width() / film_.height();
}

int RenderSession::completedRows() const {
    return static_cast<int>(stats_.counters.sample_count / film_.width() % film_.height());
}

void RenderSession::renderPass(int max_rows) {
    if (max_rows <= 0) throw std::invalid_argument("Row budget must be positive");
    const auto index = completedSPP();
    if (index > std::numeric_limits<std::uint32_t>::max()) {
        throw std::overflow_error("Path sample index exhausted");
    }

    const int first = completedRows();
    const int end = first + std::min(max_rows, film_.height() - first);
    const RenderContext context(scene_, settings_, camera_, lights_);
    const auto start_time = std::chrono::steady_clock::now();
    for (int y = first; y < end; ++y) {
        integrator_.renderRow(context, film_, y, static_cast<std::uint32_t>(index), 1, stats_.counters);
    }
    stats_.integration_time += std::chrono::steady_clock::now() - start_time;
}
