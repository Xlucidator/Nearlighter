#ifndef NEARLIGHTER_RENDER_INTEGRATOR_H
#define NEARLIGHTER_RENDER_INTEGRATOR_H

#include <nearlighter/material/scattering.h>
#include <nearlighter/render/film.h>
#include <nearlighter/render/render_settings.h>
#include <nearlighter/sampling/sampleable_function.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>

class HitRecord;
class RenderContext;
class Ray;
class Sampler;
class Scene;
class SurfacePDF;
struct SurfaceRecord;

/** Row-level integration state. */
struct RenderProgress {
    int completed_rows = 0;
    int total_rows = 0;
    std::chrono::duration<double> integration_time{};
};

/**
 * Receives row-level progress and a read-only view of the partial Film.
 *
 * Rows before completed_rows contain their final sample counts.
 * The Film reference is valid only during this callback.
 */
using RenderProgressCallback =
    std::function<void(const RenderProgress&, const Film&)>;

/** Low-overhead aggregate diagnostics produced by one integration pass. */
struct IntegratorCounters {
    std::uint64_t sample_count = 0;
    std::uint64_t camera_rays = 0;
    std::uint64_t continuation_rays = 0;
    std::uint64_t shadow_rays = 0;
    std::uint64_t surface_interactions = 0;
    std::uint64_t medium_interactions = 0;
    std::uint64_t path_length_sum = 0;
    std::uint64_t max_depth_terminations = 0;
    std::uint64_t russian_roulette_terminations = 0;
    std::uint64_t invalid_pdf_terminations = 0;
    std::uint64_t invalid_contributions = 0;
};

/** Integration result excluding wall time measured by Renderer. */
struct IntegrationResult {
    IntegratorCounters counters;
    std::chrono::steady_clock::duration callback_time{};
};

/** Complete render algorithm that owns primary-path scheduling. */
class Integrator {
public:
    virtual ~Integrator() = default;

    /** Integrates every configured primary sample into the supplied Film. */
    virtual IntegrationResult render(
        const RenderContext& context, Film& film,
        RenderProgressCallback progress_callback) const = 0;
};

/** Iterative Surface and Volume Path Tracer */
class PathIntegrator final : public Integrator {
public:
    explicit PathIntegrator(PathIntegratorOptions options);

    /** Checks Scene Content against the Requested Sampling Mode before Tracing */
    static void validateScene(const Scene& scene, const PathIntegratorOptions& options);

    IntegrationResult render(
        const RenderContext& context, Film& film,
        RenderProgressCallback progress_callback) const override;

private:
    friend class RenderSession;

    using DirectionResponse = SampleableFunction<Vec3f, Vec3f, Color, std::optional<ScatteringSample>>;
    struct PreviousScatter;

    // ========== Path Integration ==========

    /** Accumulate the same consecutive sample range at every pixel in one row. */
    void renderRow(const RenderContext& context, Film& film, int y,
                   std::uint32_t first_sample, int count, IntegratorCounters& counters) const;

    FilmSample trace(const Ray& camera_ray, const RenderContext& context,
                     Sampler& sampler, IntegratorCounters& counters) const;

    static void addContribution(FilmSample& sample, const Color& contribution,
                                int scattering_events, IntegratorCounters& counters);


    // ========== Sampling Estimators ==========

    /** Local direct radiance from one explicit light sample. */
    Color estimateDirectLight(const HitRecord& record, const DirectionResponse& response, float time,
                              const RenderContext& context, Sampler& sampler,
                              IntegratorCounters& counters) const;

    /** Surface or environment emission has unit weight without a competing light proposal. */
    float emissionWeight(const std::optional<PreviousScatter>& previous,
                         const SurfaceRecord* emitter, const Vec3f& direction,
                         const RenderContext& context) const;

    /** One continuation sample from the equal mixture of material and target proposals. */
    static std::optional<ScatteringSample> sampleTargetMixture(
        const HitRecord& record, const DirectionResponse& response,
        const SurfacePDF& targets, Sampler& sampler);

    PathIntegratorOptions options_;
};

#endif  // NEARLIGHTER_RENDER_INTEGRATOR_H
