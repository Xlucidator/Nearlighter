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

/** Previous BSDF sample used to weight endpoint emission. */
struct PathIntegrator::PreviousScatter {
    HitRecord vertex;
    float bsdf_pdf;
};

PathIntegrator::PathIntegrator(PathIntegratorOptions options) : options_(options) {
    if (options.max_depth <= 0 || options.russian_roulette_start_depth < 0) {
        throw std::invalid_argument("Path depth must be positive and roulette depth nonnegative");
    }
}

void PathIntegrator::validateScene(const Scene& scene, const PathIntegratorOptions& options) {
    if (!options.usesNEE()) return;
    std::ostringstream issues;
    if (scene.containsMedia()) {
        issues << "\n- media require path-scattering or path-mixture (volume NEE is unavailable)";
    }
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
        for (int x = 0; x < settings.image_width; ++x) {
            for (int i = 0; i < settings.samples_per_pixel; ++i) {
                Sampler sampler(derivePathSeed(
                    settings.seed, static_cast<std::uint32_t>(x),
                    static_cast<std::uint32_t>(y),
                    static_cast<std::uint32_t>(i)));
                const Ray ray = context.camera().generateRay(x, y, sampler);
                ++result.counters.camera_rays;
                film.addSample(x, y, trace(ray, context, sampler, result.counters));
            }
        }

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

    result.counters.sample_count =
        static_cast<std::uint64_t>(settings.image_width) *
        static_cast<std::uint64_t>(settings.image_height) *
        static_cast<std::uint64_t>(settings.samples_per_pixel);
    return result;
}

FilmSample PathIntegrator::trace(const Ray& camera_ray, const RenderContext& context,
                                 Sampler& sampler, IntegratorCounters& counters) const {
    const Scene& scene = context.scene();
    const bool explicit_lighting = options_.usesNEE() && !scene.lights().empty();
    const bool mix_targets = options_.sampling == PathSamplingMode::PathMixture &&
                             !scene.samplingTargets().empty();

    FilmSample result{};
    Ray ray = camera_ray;
    Color path_throughput(1, 1, 1);
    int scattering_events = 0;
    float eta_scale = 1.0f;
    std::optional<PreviousScatter> previous_reflection;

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
            const float mis_weight = previous_reflection
                ? emissionWeight(*previous_reflection, hit ? &record : nullptr, ray.direction(), context)
                : 1.0f;
            addContribution(result, path_throughput * emitted * mis_weight, scattering_events, counters);
        }
        if (!hit) break;
        if (scattering_events >= options_.max_depth) {
            ++counters.max_depth_terminations;
            break;
        }

        /* ===== Scattering ===== */
        const ScatteringResponse scattering = record.material().scattering(record);
        if (std::holds_alternative<std::monostate>(scattering)) break;
        const BSDF* bsdf = surface ? &std::get<BSDF>(scattering) : nullptr;
        if (bsdf && bsdf->empty()) break;
        const DirectionResponse& response = bsdf ? static_cast<const DirectionResponse&>(*bsdf)
                                                : std::get<PhaseResponse>(scattering);
        const bool has_continuous_response = !bsdf ||
            hasAnyFlag(bsdf->flags(), BxDFFlags::Diffuse | BxDFFlags::Glossy);

        /* ----- Direct Lighting (NEE) ----- */
        if (explicit_lighting && bsdf && has_continuous_response) {
            const Color direct = estimateDirect(record, *bsdf, ray.time(), context, sampler, counters);
            addContribution(result, path_throughput * direct, scattering_events + 1, counters);
        }

        /* ----- Path Continuation ----- */
        const auto sample = mix_targets && has_continuous_response
            ? sampleTargetMixture(record, response, SurfacePDF(scene.samplingTargets(), record.point()), sampler)
            : response.sample(record.outgoing(), sampler);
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

        // A mixed BSDF can sample a delta event even after NEE.
        if (explicit_lighting && hasAnyFlag(sample->flags, BxDFFlags::Reflection) &&
            !hasAnyFlag(sample->flags, BxDFFlags::Specular)) {
            previous_reflection = PreviousScatter{record, sample->pdf};
        } else {
            previous_reflection.reset();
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

Color PathIntegrator::estimateDirect(const HitRecord& record, const BSDF& bsdf, float time,
                                     const RenderContext& context, Sampler& sampler,
                                     IntegratorCounters& counters) const {
    /* ----- Light Proposal ----- */
    const auto selected = context.lightSampler().select(sampler.next1D());
    if (!selected) return {};
    const auto light = selected->light->sampleLi(record, time, sampler);
    if (!light || !(light->endpoint_t > 0.0f) || isBlack(light->radiance)) return {};
    const float light_pdf = selected->pmf * light->pdf;
    if (!(light_pdf > 0.0f) || !std::isfinite(light_pdf) || !finiteColor(light->radiance)) return {};

    /* ----- Surface Response and Visibility ----- */
    const SurfaceRecord& surface = record.surface();
    if (geometricSide(surface, light->incoming) != BxDFFlags::Reflection) return {};
    const Color value = bsdf.evaluate(surface.outgoing, light->incoming);
    const float cosine = std::fabs(dot(surface.normal, light->incoming));
    if (isBlack(value) || cosine == 0.0f) return {};

    const Ray shadow_ray = record.spawnRay(light->incoming, time);
    // Query positive hits up to the light, including the last float before its endpoint.
    const Interval segment(std::numeric_limits<float>::denorm_min(), light->endpoint_t);
    HitRecord blocker;
    ++counters.shadow_rays;
    if (context.scene().world().hit(shadow_ray, segment, blocker, sampler) &&
        blocker.t() < light->endpoint_t) return {};

    /* ----- Direct Light Estimate ----- */
    // Compare both proposals at the direction drawn from the light.
    const float mis_weight = options_.sampling == PathSamplingMode::DirectMIS
        ? powerHeuristic(light_pdf, bsdf.PDF(surface.outgoing, light->incoming)) : 1.0f;
    return value * light->radiance * (cosine * mis_weight / light_pdf);
}

float PathIntegrator::emissionWeight(const PreviousScatter& previous, const HitRecord* emitter,
                                     const Vec3f& direction, const RenderContext& context) const {
    const Scene& scene = context.scene();
    const Light* light = emitter ? static_cast<const Light*>(scene.findAreaLights(emitter->primitive()))
                                 : scene.environment();
    if (!light) return 1.0f;
    const float light_pdf = context.lightSampler().PMF(*light) *
                            light->PDFLi(previous.vertex, unit_vector(direction));
    // A ray can reach an emitter outside the light proposal's directional support.
    if (!(light_pdf > 0.0f) || !std::isfinite(light_pdf)) return 1.0f;
    if (options_.sampling == PathSamplingMode::DirectNEE) return 0.0f;
    return powerHeuristic(previous.bsdf_pdf, light_pdf);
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
