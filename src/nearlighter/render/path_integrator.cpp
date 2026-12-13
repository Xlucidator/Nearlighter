#include <nearlighter/render/integrator.h>
#include <nearlighter/render/render_context.h>

#include <nearlighter/scene/light/area_light.h>
#include <nearlighter/scene/light/environment_light.h>
#include <nearlighter/material/material.h>
#include <nearlighter/sampling/pdf.h>
#include <nearlighter/sampling/sampler.h>
#include <nearlighter/scene/scene.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace {

bool finiteColor(const Color& value) {
    return std::isfinite(value.x()) && std::isfinite(value.y()) && std::isfinite(value.z());
}

bool isBlack(const Color& value) {
    return value.x() == 0.0f && value.y() == 0.0f && value.z() == 0.0f;
}

float maximumComponent(const Color& value) {
    return std::max({value.x(), value.y(), value.z()});
}

float powerHeuristic(float first_pdf, float second_pdf) {
    // Double intermediates avoid overflow for concentrated glossy proposals.
    const double first_squared = double(first_pdf) * first_pdf;
    const double second_squared = double(second_pdf) * second_pdf;
    const double denominator = first_squared + second_squared;
    return denominator > 0.0 ? float(first_squared / denominator) : 0.0f;
}

BxDFFlags geometricSide(const SurfaceRecord& surface, const Vec3f& incoming) {
    const float sides = dot(surface.outgoing, surface.geometric_normal) *
                        dot(incoming, surface.geometric_normal);
    if (sides > 0.0f) return BxDFFlags::Reflection;
    if (sides < 0.0f) return BxDFFlags::Transmission;
    return BxDFFlags::None;
}

}  // namespace

/** Previous direction sample that competes with explicit light sampling. */
struct PathIntegrator::PreviousScatter {
    HitRecord vertex;
    float scatter_pdf;
};

PathIntegrator::PathIntegrator(PathIntegratorOptions options) : options_(options) {
    if (options.max_depth <= 0 || options.russian_roulette_start_depth < 0) {
        throw std::invalid_argument("Path depth must be positive and roulette depth nonnegative");
    }
}

void PathIntegrator::validateScene(const Scene& scene, const PathIntegratorOptions& options) {
    if (!options.usesNEE()) return;
    std::ostringstream issues;
    if (!scene.inspectionComplete()) issues << "\n- custom Intersectable content cannot be inspected for NEE";
    if (scene.unsampleableEmitterCount()) {
        issues << "\n- emissive surfaces without direction PDFs require path-scattering or path-mixture";
    }
    if (!issues.str().empty()) {
        throw std::invalid_argument("Scene is incompatible with this sampling mode:" + issues.str());
    }
}

IntegrationResult PathIntegrator::render(
    const RenderContext& context, Film& film,
    RenderProgressCallback progress_callback) const {
    using Clock = std::chrono::steady_clock;
    const auto integration_start = Clock::now();
    IntegrationResult result;
    const RenderSettings& settings = context.settings();

    for (int y = 0; y < settings.image_height; ++y) {
        renderRow(context, film, y, 0, settings.samples_per_pixel, result.counters);

        if (progress_callback) {
            const auto callback_start = Clock::now();
            progress_callback(
                RenderProgress{
                    y + 1, settings.image_height,
                    callback_start - integration_start - result.callback_time},
                film);
            result.callback_time += Clock::now() - callback_start;
        }
    }

    return result;
}

void PathIntegrator::renderRow(const RenderContext& context, Film& film, int y,
                               std::uint32_t first_sample, int count, IntegratorCounters& counters) const {
    const RenderSettings& settings = context.settings();
    for (int x = 0; x < settings.image_width; ++x) {
        for (int i = 0; i < count; ++i) {
            // Only the pixel and its absolute sample index identify a path within this render.
            Sampler sampler(derivePathSeed(settings.seed, x, y, first_sample + i));
            const Ray ray = context.camera().generateRay(x, y, sampler);
            ++counters.camera_rays;
            film.addSample(x, y, trace(ray, context, sampler, counters));
        }
    }
    counters.sample_count += static_cast<std::uint64_t>(settings.image_width) * count;
}

FilmSample PathIntegrator::trace(const Ray& camera_ray, const RenderContext& context,
                                 Sampler& sampler, IntegratorCounters& counters) const {
    const Scene& scene = context.scene();
    const bool explicit_lighting = options_.usesNEE() && !scene.lights().empty();
    const bool mix_targets = options_.sampling == PathSamplingMode::PathMixture &&
                             !scene.samplingTargets().empty();

    FilmSample result{};
    Ray ray = camera_ray;
    Color path_throughput(1, 1, 1);  // Camera contribution per unit radiance at the current vertex.
    int scattering_events = 0;       // Number of scattering events before this vertex.
    float eta_scale = 1.0f;          // Russian roulette correction for refractive paths.
    std::optional<PreviousScatter> previous_scatter;

    while (true) {
        /* ===== Closest Event ===== */
        HitRecord record;
        const bool hit = scene.world().hit(ray, Interval(0.0f, infinity), record, sampler);
        const SurfaceRecord* surface = hit && record.isSurface() ? &record.surface() : nullptr;
        if (hit) {
            ++counters.path_length_sum;
            if (surface) ++counters.surface_interactions;
            else ++counters.medium_interactions;
        }

        /* ===== Emission ===== */
        Color emitted;
        if (surface) {
            emitted = record.material().emission(record, surface->outgoing);
        } else if (!hit && scene.environment()) {
            emitted = scene.environment()->evaluateLi(unit_vector(ray.direction()));
        } else if (hit && record.material().isEmissive()) {
            throw std::invalid_argument("Volume emission requires integration along a segment");
        }

        if (!isBlack(emitted)) {
            // Only this source emission competes with the light sample at the previous vertex.
            const float emission_weight = emissionWeight(previous_scatter, surface, ray.direction(), context);
            addContribution(result, path_throughput * emitted * emission_weight, scattering_events, counters);
        }
        if (!hit) break;
        if (scattering_events >= options_.max_depth) {
            ++counters.max_depth_terminations;
            break;
        }

        /* ===== Scattering ===== */
        const ScatteringResponse scattering = record.material().scattering(record);
        if (std::holds_alternative<std::monostate>(scattering)) break;

        const DirectionResponse* response;
        bool has_continuous_response;
        if (surface) {
            const BSDF& bsdf = std::get<BSDF>(scattering);
            if (bsdf.empty()) break;
            response = &bsdf;
            has_continuous_response = hasAnyFlag(bsdf.flags(), BxDFFlags::Diffuse | BxDFFlags::Glossy);
        } else {
            response = &std::get<PhaseResponse>(scattering);
            has_continuous_response = true;
        }

        /* ----- Direct Lighting (NEE) ----- */
        const bool use_nee = explicit_lighting && has_continuous_response;
        if (use_nee) {
            const Color direct_light = estimateDirectLight(record, *response, ray.time(), context, sampler, counters);
            addContribution(result, path_throughput * direct_light, scattering_events + 1, counters);
        }

        /* ----- Path Continuation ----- */
        const auto sample = mix_targets && has_continuous_response
            ? sampleTargetMixture(record, *response, SurfacePDF(scene.samplingTargets(), record.point()), sampler)
            : response->sample(record.outgoing(), sampler);
        if (!sample) break;
        if (surface && !hasAnyFlag(sample->flags, geometricSide(*surface, sample->incoming))) break;
        if (!(sample->pdf > 0.0f) || !std::isfinite(sample->pdf)) {
            ++counters.invalid_pdf_terminations;
            break;
        }
        const float projection = surface ? std::fabs(dot(surface->normal, sample->incoming)) : 1.0f;
        path_throughput = path_throughput * (sample->value * (projection / sample->pdf));
        if (!finiteColor(path_throughput) || maximumComponent(path_throughput) < 0.0f) {
            ++counters.invalid_contributions;
            break;
        }
        if (maximumComponent(path_throughput) == 0.0f) break;

        // NEE covers phase samples and continuous reflection, even when its shadow ray was blocked.
        // A mixed BSDF can still draw a delta event after NEE.
        const bool continuous_reflection = hasAnyFlag(sample->flags, BxDFFlags::Reflection) &&
                                           !hasAnyFlag(sample->flags, BxDFFlags::Specular);
        if (use_nee && (!surface || continuous_reflection)) {
            previous_scatter = PreviousScatter{record, sample->pdf};
        } else {
            previous_scatter.reset();
        }
        ray = record.spawnRay(sample->incoming, ray.time());
        eta_scale *= sample->eta * sample->eta;
        ++scattering_events;
        ++counters.continuation_rays;

        /* ===== Russian Roulette ===== */
        if (options_.russian_roulette_start_depth > 0 &&
            scattering_events >= options_.russian_roulette_start_depth) {
            const float survival = std::clamp(maximumComponent(path_throughput * eta_scale), 0.0f, 0.95f);
            if (!(survival > 0.0f) || sampler.next1D() >= survival) {
                ++counters.russian_roulette_terminations;
                break;
            }
            path_throughput /= survival;
        }
    }
    return result;
}

Color PathIntegrator::estimateDirectLight(const HitRecord& record, const DirectionResponse& response, float time,
                                          const RenderContext& context, Sampler& sampler,
                                          IntegratorCounters& counters) const {
    /* ----- Light Proposal ----- */
    const auto selected = context.lightSampler().select(sampler.next1D());
    if (!selected) return {};
    const auto light = selected->light->sampleLi(record, time, sampler);
    if (!light || !(light->endpoint_t > 0.0f) || isBlack(light->radiance)) return {};
    const float light_pdf = selected->pmf * light->pdf;
    if (!(light_pdf > 0.0f) || !std::isfinite(light_pdf) || !finiteColor(light->radiance)) return {};

    /* ----- Scattering Response ----- */
    float projection = 1.0f;
    if (record.isSurface()) {
        const SurfaceRecord& surface = record.surface();
        if (geometricSide(surface, light->incoming) != BxDFFlags::Reflection) return {};
        projection = std::fabs(dot(surface.normal, light->incoming));
    }
    const Color value = response.evaluate(record.outgoing(), light->incoming);
    if (isBlack(value) || projection == 0.0f) return {};

    /* ----- Visibility and Transmittance ----- */
    const Ray shadow_ray = record.spawnRay(light->incoming, time);
    // Query positive hits up to the light, including the last float before its endpoint.
    const Interval segment(std::numeric_limits<float>::denorm_min(), light->endpoint_t);
    HitRecord blocker;
    ++counters.shadow_rays;
    // Free flight lets the shadow ray through with probability equal to segment transmittance.
    if (context.scene().world().hit(shadow_ray, segment, blocker, sampler) &&
        blocker.t() < light->endpoint_t) return {};

    /* ----- Direct Light Estimate ----- */
    // Compare both proposals at the direction drawn from the light.
    const float mis_weight = options_.sampling == PathSamplingMode::DirectMIS
        ? powerHeuristic(light_pdf, response.PDF(record.outgoing(), light->incoming)) : 1.0f;
    return value * light->radiance * (projection * mis_weight / light_pdf);
}

float PathIntegrator::emissionWeight(const std::optional<PreviousScatter>& previous,
                                     const SurfaceRecord* emitter, const Vec3f& direction,
                                     const RenderContext& context) const {
    if (!previous) return 1.0f;
    const Scene& scene = context.scene();
    const Light* light = emitter ? static_cast<const Light*>(scene.findAreaLights(*emitter->primitive))
                                 : scene.environment();
    if (!light) return 1.0f;
    const float light_pdf = context.lightSampler().PMF(*light) *
                            light->PDFLi(previous->vertex, unit_vector(direction));
    // Keep the full emission when the light proposal cannot sample this direction.
    if (!(light_pdf > 0.0f) || !std::isfinite(light_pdf)) return 1.0f;
    if (options_.sampling == PathSamplingMode::DirectMIS) {
        return powerHeuristic(previous->scatter_pdf, light_pdf);
    }
    return 0.0f;  // DirectNEE assigns this connection to the light sample.
}

std::optional<ScatteringSample> PathIntegrator::sampleTargetMixture(
    const HitRecord& record, const DirectionResponse& response, const SurfacePDF& targets, Sampler& sampler) {
    /* ----- One Direction from Either Proposal ----- */
    std::optional<ScatteringSample> sample;
    if (sampler.next1D() < 0.5f) {
        sample = response.sample(record.outgoing(), sampler);
        if (!sample) return std::nullopt;
    } else {
        const Vec3f direction = targets.generate(sampler);
        if (direction.near_zero()) return std::nullopt;
        const Vec3f incoming = unit_vector(direction);
        const auto side = record.isSurface() ? geometricSide(record.surface(), incoming) : BxDFFlags::None;
        sample = ScatteringSample{response.evaluate(record.outgoing(), incoming), incoming,
                                  response.PDF(record.outgoing(), incoming), side};
    }

    /* ----- Probability under the Combined Proposal ----- */
    sample->pdf *= 0.5f;
    // Only the material proposal places probability mass on a delta event.
    if (!hasAnyFlag(sample->flags, BxDFFlags::Specular)) {
        sample->pdf += 0.5f * targets.value(sample->incoming);
    }
    return sample;
}

void PathIntegrator::addContribution(FilmSample& sample, const Color& contribution,
                                     int scattering_events, IntegratorCounters& counters) {
    if (!finiteColor(contribution)) {
        ++counters.invalid_contributions;
        return;
    }
    sample.beauty += contribution;
    if (scattering_events == 0) sample.emission += contribution;
    else if (scattering_events == 1) sample.direct += contribution;
    else sample.indirect += contribution;
}
