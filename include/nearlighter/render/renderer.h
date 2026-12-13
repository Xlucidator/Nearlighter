#ifndef NEARLIGHTER_RENDER_RENDERER_H
#define NEARLIGHTER_RENDER_RENDERER_H

#include <nearlighter/render/camera.h>
#include <nearlighter/render/integrator.h>
#include <nearlighter/render/light_sampler.h>
#include <nearlighter/render/render_settings.h>

#include <chrono>
#include <cstdint>
#include <limits>

class Scene;

/** Render Timings and Path Counters */
struct RenderStats {
    std::chrono::duration<double> camera_preparation_time{};
    std::chrono::duration<double> light_sampler_preparation_time{};
    std::chrono::duration<double> film_allocation_time{};

    /** Per-render setup only; Scene construction is measured separately. */
    std::chrono::duration<double> preparation_time{};
    std::chrono::duration<double> integration_time{};

    IntegratorCounters counters;

    double samplesPerSecond() const {
        if (integration_time.count() <= 0.0) return 0.0;
        return static_cast<double>(counters.sample_count) / integration_time.count();
    }

    double meanPathLength() const {
        if (counters.sample_count == 0) return 0.0;
        return static_cast<double>(counters.path_length_sum) /
               static_cast<double>(counters.sample_count);
    }
};

/** Completed Film and Render Metrics */
struct RenderResult {
    Film film;
    RenderStats stats;

    /** Convenience view of the Film beauty layer. */
    const Image& image() const { return film.beauty(); }
};

/**
 * Progressive integration for a single immutable scene and configuration.
 *
 * The caller keeps the Scene alive and stationary. The session owns its Film.
 * Read the Film and statistics only between calls on the rendering thread.
 */
class RenderSession {
public:
    RenderSession(const RenderSession&) = delete;
    RenderSession& operator=(const RenderSession&) = delete;
    RenderSession(RenderSession&&) noexcept = default;

    /**
     * Add one sample per pixel, stopping at the end of this pass or after max_rows.
     * A partial pass resumes at the first unfinished row on the next call.
     * The caller controls the stopping SPP independently of RenderSettings.
     */
    void renderPass(int max_rows = std::numeric_limits<int>::max());

    /** Full-image SPP and the number of rows with one additional sample. */
    std::uint64_t completedSPP() const;
    int completedRows() const;

    const Film& film() const { return film_; }
    const RenderStats& stats() const { return stats_; }

private:
    friend class Renderer;

    RenderSession(const Scene& scene, RenderSettings settings, Camera::Prepared camera,
                  LightSampler lights, Film film, RenderStats stats);

    const Scene& scene_;
    RenderSettings settings_;
    Camera::Prepared camera_;
    LightSampler lights_;
    PathIntegrator integrator_;
    Film film_;
    RenderStats stats_;
};

/**
 * Render Job Preparation and Dispatch
 *
 * Responsibilities:
 * - Owns job configuration and prepares camera, light selector, and Film.
 * - Reuses the assembled Scene world and lights across render jobs.
 * - Delegates light transport to the Integrator.
 */
class Renderer {
public:
    explicit Renderer(RenderSettings settings = {});

    const RenderSettings& settings() const { return settings_; }

    /** Prepare a progressive session borrowing an immutable Scene. */
    RenderSession start(const Scene& scene) const;
    RenderSession start(const Scene&&) const = delete;

    /**
     * Deterministic Integration into a Typed Film
     *
     * Uses this Renderer's settings; Scene defaults are not applied implicitly.
     * Pass scene.defaultRenderSettings() at construction to adopt those defaults.
     */
    RenderResult render(
        const Scene& scene,
        RenderProgressCallback progress_callback = {}) const;

private:
    RenderSettings settings_;
};

#endif  // NEARLIGHTER_RENDER_RENDERER_H
