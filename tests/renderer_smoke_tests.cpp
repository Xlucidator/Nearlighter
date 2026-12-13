#include "test_support.h"
#include <nearlighter/material/medium/homogeneous.h>
#include <nearlighter/material/medium/isotropic.h>
#include <nearlighter/material/surface/metal.h>
#include <nearlighter/shape/quad.h>

#include <nearlighter/material/surface/emissive.h>
#include <nearlighter/material/surface/lambertian.h>
#include <nearlighter/render/renderer.h>
#include <nearlighter/scene/object/primitive.h>
#include <nearlighter/scene/scene.h>
#include <nearlighter/shape/sphere.h>
#include <nearlighter/shape/triangle.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <stdexcept>

namespace {

Scene makeScene() {
    Camera camera;
    camera.vertical_fov = 45.0f;
    camera.position = Point3f(0.0f, 0.0f, 0.0f);
    camera.look_at = Point3f(0.0f, 0.0f, -1.0f);
    camera.focus_distance = 1.0f;

    RenderSettings settings;
    settings.image_width = 13;
    settings.image_height = 11;
    settings.samples_per_pixel = 3;
    settings.path.max_depth = 4;
    settings.seed = 123;

    LinearAggregate world;
    world.add(std::make_shared<Primitive>(
        std::make_shared<Sphere>(Point3f(0.0f, 0.0f, -1.0f), 0.5f),
        std::make_shared<Emissive>(Color(2.0f, 1.0f, 0.5f))));
    return Scene("Renderer smoke test", camera, settings,
                 Color(0.05f, 0.1f, 0.2f), std::move(world));
}

Scene makePathScene() {
    Camera camera;
    camera.vertical_fov = 45.0f;
    camera.position = Point3f(0.0f, 0.0f, 0.0f);
    camera.look_at = Point3f(0.0f, 0.0f, -1.0f);
    camera.focus_distance = 1.0f;

    RenderSettings settings;
    settings.image_width = 13;
    settings.image_height = 11;
    settings.samples_per_pixel = 4;
    settings.path.max_depth = 4;
    settings.seed = 321;

    LinearAggregate world;
    world.add(std::make_shared<Primitive>(
        std::make_shared<Sphere>(Point3f(0.0f, 0.0f, -1.0f), 0.5f),
        std::make_shared<Lambertian>(Color(0.4f, 0.5f, 0.6f))));
    return Scene("Path smoke test", camera, settings,
                 Color(0.2f, 0.25f, 0.3f), std::move(world));
}

bool imagesEqual(const Image& lhs, const Image& rhs) {
    if (lhs.width() != rhs.width() || lhs.height() != rhs.height()) {
        return false;
    }
    for (std::size_t index = 0; index < lhs.pixels().size(); ++index) {
        const Color& a = lhs.pixels()[index];
        const Color& b = rhs.pixels()[index];
        if (a.x() != b.x() || a.y() != b.y() || a.z() != b.z()) {
            return false;
        }
    }
    return true;
}

void testRenderer(nearlighter::test::Context& context) {
    const Scene scene = makeScene();
    RenderSettings settings = scene.defaultRenderSettings();
    const Renderer renderer(settings);
    int progress_updates = 0;
    bool progress_contract_valid = true;
    double previous_integration_time = 0.0;
    const RenderResult first = renderer.render(
        scene,
        [&](const RenderProgress& progress, const Film& partial_film) {
            const Image& partial_image = partial_film.beauty();
            ++progress_updates;
            progress_contract_valid &=
                progress.completed_rows == progress_updates &&
                progress.total_rows == settings.image_height &&
                partial_image.width() == settings.image_width &&
                partial_image.height() == settings.image_height &&
                progress.integration_time.count() >=
                    previous_integration_time;
            previous_integration_time = progress.integration_time.count();
        }
    );
    const RenderResult second = renderer.render(scene);

    context.expectTrue(first.image().width() == settings.image_width,
                       "rendered image width should match RenderSettings");
    context.expectTrue(first.image().height() == settings.image_height,
                       "rendered image height should match RenderSettings");
    context.expectTrue(imagesEqual(first.image(), second.image()),
                       "equal scene settings and seed should reproduce every pixel");
    context.expectTrue(progress_updates == settings.image_height,
                       "Renderer should report each completed image row");
    context.expectTrue(progress_contract_valid,
                       "render progress should be ordered and match the output image");

    bool non_black = false;
    bool all_finite = true;
    for (const Color& pixel : first.image().pixels()) {
        non_black |= pixel.x() != 0.0f || pixel.y() != 0.0f ||
                     pixel.z() != 0.0f;
        all_finite &= std::isfinite(pixel.x()) && std::isfinite(pixel.y()) &&
                      std::isfinite(pixel.z());
    }
    context.expectTrue(non_black, "smoke render should not be entirely black");
    context.expectTrue(all_finite,
                       "smoke render should contain only finite pixel values");

    const std::uint64_t expected_samples =
        static_cast<std::uint64_t>(settings.image_width) *
        static_cast<std::uint64_t>(settings.image_height) *
        static_cast<std::uint64_t>(settings.samples_per_pixel);
    context.expectTrue(first.stats.counters.sample_count == expected_samples,
                       "render statistics should report every primary sample");
    context.expectTrue(first.stats.integration_time.count() >= 0.0,
                       "render integration time should not be negative");

    RenderSettings changed_settings = settings;
    ++changed_settings.seed;
    const RenderResult changed = Renderer(changed_settings).render(scene);
    context.expectFalse(imagesEqual(first.image(), changed.image()),
                        "changing the render seed should change sampled pixels");
}

void testProgressiveRendering(nearlighter::test::Context& context) {
    RenderSettings settings;
    settings.image_width = 13;
    settings.image_height = 11;
    settings.seed = 321;
    settings.aovs = FilmAOV::All;
    settings.path.max_depth = 6;
    settings.path.russian_roulette_start_depth = 2;

    const auto light = std::make_shared<Primitive>(
        std::make_shared<Sphere>(Point3f(0.7f, 0.7f, -1.5f), 0.35f),
        std::make_shared<Emissive>(Color(3, 2, 1)));
    LinearAggregate world(light);
    world.add(std::make_shared<Primitive>(
        std::make_shared<Sphere>(Point3f(0, 0, -2), 0.7f),
        std::make_shared<Lambertian>(Color(0.6f, 0.8f, 0.7f))));
    world.add(std::make_shared<Primitive>(
        std::make_shared<Quad>(Point3f(-4, -0.7f, -5), Vec3f(8, 0, 0), Vec3f(0, 0, 6)),
        std::make_shared<Lambertian>(Color(0.8f, 0.7f, 0.6f))));
    const Scene scene("progressive", Camera(), settings, Color(0.2f, 0.3f, 0.4f), world, {light});

    for (auto mode : {PathSamplingMode::PathScattering, PathSamplingMode::PathMixture,
                      PathSamplingMode::DirectNEE, PathSamplingMode::DirectMIS}) {
        settings.path.sampling = mode;
        settings.samples_per_pixel = 1;
        auto session = Renderer(settings).start(scene);
        session.renderPass(3);
        context.expectTrue(session.completedSPP() == 0 && session.completedRows() == 3 &&
                               session.stats().counters.sample_count == 39 &&
                               session.film().sampleCountAt(12, 2) == 1 &&
                               session.film().sampleCountAt(0, 3) == 0,
                           "a partial pass reports only rows actually sampled");
        bool rejected = false;
        try {
            session.renderPass(0);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        context.expectTrue(rejected, "zero row budget must not stall a render loop");

        session.renderPass();
        for (int target : {1, 4, 16}) {
            for (int pass = static_cast<int>(session.completedSPP()); pass < target; ++pass) {
                session.renderPass(4);
                session.renderPass(4);
                session.renderPass(4);
            }
            settings.samples_per_pixel = target;
            const auto reference = Renderer(settings).render(scene);
            const auto& film = session.film();
            const auto& a = session.stats().counters;
            const auto& b = reference.stats.counters;
            context.expectTrue(session.completedSPP() == static_cast<std::uint64_t>(target) &&
                                   session.completedRows() == 0 && a.sample_count == b.sample_count &&
                                   a.camera_rays == b.camera_rays && a.continuation_rays == b.continuation_rays &&
                                   a.shadow_rays == b.shadow_rays && a.path_length_sum == b.path_length_sum &&
                                   a.surface_interactions == b.surface_interactions &&
                                   a.medium_interactions == b.medium_interactions &&
                                   a.max_depth_terminations == b.max_depth_terminations &&
                                   a.russian_roulette_terminations == b.russian_roulette_terminations &&
                                   a.invalid_pdf_terminations == b.invalid_pdf_terminations &&
                                   a.invalid_contributions == b.invalid_contributions,
                               "partial passes preserve all path counts at each SPP target");
            context.expectTrue(imagesEqual(film.beauty(), reference.image()) &&
                                   imagesEqual(film.emission(), reference.film.emission()) &&
                                   imagesEqual(film.direct(), reference.film.direct()) &&
                                   imagesEqual(film.indirect(), reference.film.indirect()) &&
                                   imagesEqual(film.variance(), reference.film.variance()) &&
                                   imagesEqual(film.standardError(), reference.film.standardError()),
                               "resuming a partial pass reproduces every synchronous Film layer exactly");
        }
    }
}

void testPathIntegrator(nearlighter::test::Context& context) {
    const Scene scene = makePathScene();
    RenderSettings settings = scene.defaultRenderSettings();

    context.expectTrue(settings.path.sampling == PathSamplingMode::DirectMIS,
                       "default render settings should select direct MIS");
    settings.aovs = FilmAOV::All;

    const RenderResult first = Renderer(settings).render(scene);
    const RenderResult second = Renderer(settings).render(scene);
    context.expectTrue(imagesEqual(first.image(), second.image()),
                       "path integrator should preserve deterministic sampling");
    context.expectTrue(first.stats.counters.shadow_rays > 0,
                       "MIS path render should cast explicit shadow rays");
    context.expectTrue(first.stats.counters.continuation_rays > 0,
                       "path render should sample BSDF continuation rays");
    context.expectTrue(first.stats.counters.russian_roulette_terminations == 0,
                       "Russian roulette should be disabled by default");
    context.expectTrue(first.stats.counters.invalid_pdf_terminations == 0 &&
                           first.stats.counters.invalid_contributions == 0,
                       "supported diffuse path scene should avoid invalid events");

    RenderSettings beauty_settings = settings;
    beauty_settings.aovs = FilmAOV::Beauty;
    const RenderResult beauty = Renderer(beauty_settings).render(scene);
    context.expectTrue(beauty.film.enabledAOVs() == FilmAOV::Beauty,
                       "RenderSettings selects the allocated output layers");
    context.expectTrue(imagesEqual(first.image(), beauty.image()),
                       "output layers do not change deterministic path sampling");

    bool direct_contribution_found = false;
    bool decomposition_valid = true;
    for (int y = 0; y < settings.image_height; ++y) {
        for (int x = 0; x < settings.image_width; ++x) {
            const Color classified = first.film.emission().at(x, y) +
                                     first.film.direct().at(x, y) +
                                     first.film.indirect().at(x, y);
            const Color delta = first.film.beauty().at(x, y) - classified;
            decomposition_valid &= std::fabs(delta.x()) < 1e-5f &&
                                   std::fabs(delta.y()) < 1e-5f &&
                                   std::fabs(delta.z()) < 1e-5f;
            direct_contribution_found |=
                !first.film.direct().at(x, y).near_zero();
            decomposition_valid &=
                first.film.sampleCountAt(x, y) ==
                static_cast<std::uint64_t>(settings.samples_per_pixel);
        }
    }
    context.expectTrue(decomposition_valid,
                       "path Film should preserve its AOV identity and counts");
    context.expectTrue(direct_contribution_found,
                       "environment NEE should populate the direct AOV");

    RenderSettings path_scattering_settings = settings;
    path_scattering_settings.path.sampling = PathSamplingMode::PathScattering;
    const RenderResult path_scattering =
        Renderer(path_scattering_settings).render(scene);
    context.expectTrue(path_scattering.stats.counters.shadow_rays == 0,
                       "path-scattering should disable next-event estimation");

    RenderSettings direct_nee_settings = settings;
    direct_nee_settings.path.sampling = PathSamplingMode::DirectNEE;
    const RenderResult direct_nee =
        Renderer(direct_nee_settings).render(scene);
    context.expectTrue(direct_nee.stats.counters.shadow_rays > 0,
                       "direct-nee should retain next-event estimation");

    RenderSettings roulette_settings = settings;
    roulette_settings.path.russian_roulette_start_depth = 1;
    const RenderResult roulette =
        Renderer(roulette_settings).render(scene);
    context.expectTrue(roulette.stats.counters.russian_roulette_terminations > 0,
                       "enabled Russian roulette should terminate some paths");
}

}  // namespace


namespace {
/** Analytic Sum of a Diffuse Lobe and a Discrete Mirror Lobe */
class MixedSurface final : public Material {
public:
    MaterialKind kind() const override { return MaterialKind::Surface; }
    ScatteringResponse scattering(
        const HitRecord& record, [[maybe_unused]] TransportMode mode) const override {
        BSDF bsdf(ShadingFrame(record.surface().normal));
        bsdf.add(std::make_unique<LambertianBxDF>(Color(0.2f, 0.2f, 0.2f)));
        bsdf.add(std::make_unique<SpecularReflectionBxDF>(Color(0.3f, 0.3f, 0.3f)));
        return bsdf;
    }
};

/** Exposes a Volume Source without Pretending It Is Surface Radiance */
class TestEmissiveMedium final : public Material {
public:
    MaterialKind kind() const override { return MaterialKind::Medium; }
    bool isEmissive() const override { return true; }
    Color emission([[maybe_unused]] const HitRecord& record,
                   [[maybe_unused]] const Vec3f& outgoing) const override { return Color(1, 1, 1); }
    ScatteringResponse scattering(
        [[maybe_unused]] const HitRecord& record,
        [[maybe_unused]] TransportMode mode) const override {
        return PhaseResponse(Color(1, 1, 1), phase_);
    }
private:
    Isotropic phase_;
};

/** Deterministic Event Fixture; Isolates Emission Handling from Free-Flight Sampling */
class TestVolumeEvent final : public Intersectable {
public:
    bool hit(const Ray& ray, Interval ray_t, HitRecord& record,
             [[maybe_unused]] Sampler& sampler) const override {
        if (!ray_t.contains(0.5f)) return false;
        MediumRecord event;
        event.t = 0.5f;
        event.point = ray.at(event.t);
        event.outgoing = -unit_vector(ray.direction());
        event.material = &material_;
        record = event;
        return true;
    }
    const AABB& getBoundingBox() const override { return bounds_; }
private:
    TestEmissiveMedium material_;
    AABB bounds_{Point3f(-100, -100, -100), Point3f(100, 100, 100)};
};

void testUnsupportedVolumeEmission(nearlighter::test::Context& context) {
    Camera camera;
    camera.position = Point3f();
    camera.look_at = Point3f(0, 0, -1);
    RenderSettings settings;
    settings.image_width = settings.image_height = settings.samples_per_pixel = 1;
    settings.path.sampling = PathSamplingMode::PathScattering;
    const Scene scene("volume source", camera, settings, Color(),
                      LinearAggregate(std::make_shared<TestVolumeEvent>()));
    bool rejected = false;
    try { (void)Renderer(settings).render(scene); }
    catch (const std::invalid_argument& error) {
        rejected = std::string(error.what()).find("Volume emission") != std::string::npos;
    }
    context.expectTrue(rejected, "volume source needs a distance estimator, not surface emission addition");
}

void testShadowEndpoint(nearlighter::test::Context& context) {
    Camera camera;
    camera.position = Point3f(0, 0, 1);
    camera.look_at = Point3f();
    camera.vertical_fov = 0.005f;
    RenderSettings settings;
    settings.image_width = settings.image_height = 1;
    settings.samples_per_pixel = 32;
    settings.path = {1, 0, PathSamplingMode::DirectNEE};

    // The small axial light makes the shadow direction's z component round to one.
    constexpr float side = 1.0f / 1024.0f;
    constexpr float height = 10.0f;
    const Color white(1, 1, 1);
    const auto diffuse = std::make_shared<Lambertian>(white);
    LinearAggregate world;
    world.add(std::make_shared<Primitive>(
        std::make_shared<Quad>(Point3f(-1, -1, 0), Vec3f(2, 0, 0), Vec3f(0, 2, 0)), diffuse));
    world.add(std::make_shared<Primitive>(
        std::make_shared<Quad>(Point3f(-side / 2, side / 2, height), Vec3f(side, 0, 0), Vec3f(0, -side, 0)),
        std::make_shared<Emissive>(white * (height * height / (side * side)))));
    const Scene clear("visible endpoint", camera, settings, Color(), world);
    const auto visible = Renderer(settings).render(clear);
    context.expectVecNear(visible.image().at(0, 0), white / pi, 1e-5f,
                          "a receiver sees the full radiance reflected from the axial light");

    // Only the shadow segment crosses the sphere, with optical depth log(2).
    LinearAggregate fog = world;
    fog.add(std::make_shared<Primitive>(
        std::make_shared<Sphere>(Point3f(0, 0, 5), 1),
        std::make_shared<Homogeneous>(0.5f * std::log(2.0f), Color())));
    auto fog_settings = settings;
    fog_settings.samples_per_pixel = 16384;
    const Scene attenuated("shadow through fog", camera, fog_settings, Color(), fog);
    const auto through_fog = Renderer(fog_settings).render(attenuated);
    context.expectVecNear(through_fog.image().at(0, 0), white * (0.5f / pi), 0.006f,
                          "shadow rays account for medium transmittance exactly once");

    // Triangle::hit excludes its upper bound, so shortening the interval by one ULP loses this blocker.
    const float z = std::nextafter(height, 0.0f);
    world.add(std::make_shared<Primitive>(
        std::make_shared<Triangle>(Point3f(-2, -2, z), Point3f(2, -2, z), Point3f(0, 2, z)), diffuse));
    const Scene blocked("blocker just before endpoint", camera, settings, Color(), world);
    const auto shadowed = Renderer(settings).render(blocked);
    context.expectVecNear(shadowed.image().at(0, 0), Color(), 0.0f,
                          "a real triangle one float before the light blocks every shadow sample");
}

void testTwoBounceMIS(nearlighter::test::Context& context) {
    Camera camera;
    camera.position = Point3f(1, 0, 1);
    camera.look_at = Point3f(1, 0, 0);
    camera.vertical_fov = 5;
    RenderSettings settings;
    settings.image_width = settings.image_height = 1;
    settings.samples_per_pixel = 65536;
    settings.path.max_depth = 2;
    settings.seed = 91;
    settings.aovs = FilmAOV::All;

    // Near the corner each perpendicular plane covers half of the other's cosine-weighted hemisphere.
    constexpr float extent = 8192;
    const Color white(1, 1, 1);
    LinearAggregate world;
    world.add(std::make_shared<Primitive>(
        std::make_shared<Quad>(Point3f(0, -extent, 0), Vec3f(extent, 0, 0), Vec3f(0, 2 * extent, 0)),
        std::make_shared<Lambertian>(0.8f * white)));
    world.add(std::make_shared<Primitive>(
        std::make_shared<Quad>(Point3f(0, -extent, 0), Vec3f(0, 2 * extent, 0), Vec3f(0, 0, extent)),
        std::make_shared<Lambertian>(0.6f * white)));
    const Scene scene("two diffuse reflections under a uniform sky", camera, settings, white, world);

    for (auto mode : {PathSamplingMode::PathScattering, PathSamplingMode::DirectMIS}) {
        settings.path.sampling = mode;
        const auto result = Renderer(settings).render(scene);
        context.expectVecNear(result.film.direct().at(0, 0), 0.4f * white, 0.006f,
                              "half of the first plane's hemisphere sees the sky");
        context.expectVecNear(result.film.indirect().at(0, 0), 0.12f * white, 0.004f,
                              "two-bounce light keeps the full first BSDF sample weight");
    }
}

void testMovingEmitterCoverage(nearlighter::test::Context& context) {
    Camera camera;
    camera.position = Point3f(0, 0, 0.1f);
    camera.look_at = Point3f();
    camera.vertical_fov = 0.01f;
    RenderSettings settings;
    settings.image_width = settings.image_height = 1;
    settings.samples_per_pixel = 32768;
    settings.path = {1, 0, PathSamplingMode::DirectNEE};

    const Color white(1, 1, 1);
    LinearAggregate world;
    world.add(std::make_shared<Primitive>(
        std::make_shared<Quad>(Point3f(-1, -1, 0), Vec3f(2, 0, 0), Vec3f(0, 2, 0)),
        std::make_shared<Lambertian>(white)));
    world.add(std::make_shared<Primitive>(
        std::make_shared<Sphere>(Point3f(-3, 0, 2), Point3f(3, 0, 2), 1),
        std::make_shared<Emissive>(white)));
    const Scene scene("moving emitter", camera, settings, Color(), world);

    // The unit sphere gives 2 / (4 + x*x)^(3/2) at the origin as its center moves from x=-3 to x=3.
    const Color expected = white / (2.0f * std::sqrt(13.0f));
    context.expectVecNear(Renderer(settings).render(scene).image().at(0, 0), expected, 0.008f,
                          "BSDF samples recover emission beyond the light proposal's time-zero cone");
}

void testEstimatorMeans(nearlighter::test::Context& context) {
    Camera camera;
    camera.position = Point3f();
    camera.look_at = Point3f(0, 0, -1);
    camera.vertical_fov = 10;
    RenderSettings settings;
    settings.image_width = settings.image_height = 1;
    settings.samples_per_pixel = 32768;
    settings.path.max_depth = 4;
    settings.seed = 137;
    settings.aovs = FilmAOV::All;
    const auto target = std::make_shared<Primitive>(
        std::make_shared<Sphere>(Point3f(), 100),
        std::make_shared<Lambertian>(Color(1, 1, 1)));

    for (const auto& material : std::vector<std::shared_ptr<const Material>>{
            std::make_shared<Lambertian>(Color(0.5f, 0.5f, 0.5f)),
            std::make_shared<MixedSurface>()}) {
        const auto plane = std::make_shared<Primitive>(
            std::make_shared<Quad>(Point3f(-100, -100, -1), Vec3f(200, 0, 0), Vec3f(0, 200, 0)), material);
        const Scene scene("analytic surface", camera, settings, Color(1, 1, 1),
                          LinearAggregate(plane), {target});
        for (auto mode : {PathSamplingMode::PathScattering, PathSamplingMode::PathMixture,
                          PathSamplingMode::DirectNEE, PathSamplingMode::DirectMIS}) {
            settings.path.sampling = mode;
            const auto result = Renderer(settings).render(scene);
            // Constant illumination integrates the diffuse and delta coefficients directly.
            context.expectVecNear(result.image().at(0, 0), Color(0.5f, 0.5f, 0.5f), 0.015f,
                                  "all estimators retain analytic surface energy including mixed delta PMFs");
            context.expectVecNear(result.film.direct().at(0, 0), result.image().at(0, 0), 1e-6f,
                                  "single surface scattering belongs to the direct AOV");
        }
    }

    for (float albedo : {0.0f, 0.6f, 1.0f}) {
        const auto medium = std::make_shared<Primitive>(
            std::make_shared<Sphere>(Point3f(), 1),
            std::make_shared<Homogeneous>(0.7f, Color(albedo, albedo, albedo)));
        const Scene scene("analytic medium", camera, settings, Color(1, 1, 1),
                          LinearAggregate(medium), {target});
        settings.path.max_depth = 32;
        Color scattering_mean;
        for (auto mode : {PathSamplingMode::PathScattering, PathSamplingMode::PathMixture,
                          PathSamplingMode::DirectNEE, PathSamplingMode::DirectMIS}) {
            settings.path.sampling = mode;
            const auto result = Renderer(settings).render(scene);
            const Color beauty = result.image().at(0, 0);
            const auto& counters = result.stats.counters;
            context.expectTrue(counters.medium_interactions > 1000 && counters.surface_interactions == 0,
                               "the camera path scatters only in the medium");
            const bool explicit_lighting = mode == PathSamplingMode::DirectNEE || mode == PathSamplingMode::DirectMIS;
            context.expectTrue((counters.shadow_rays > 0) == (explicit_lighting && albedo > 0),
                               "only explicit lighting at scattering events traces shadow rays");
            context.expectTrue(counters.invalid_contributions == 0 && counters.invalid_pdf_terminations == 0,
                               "volume sampling produces finite contributions and valid PDFs");
            context.expectVecNear(beauty, result.film.emission().at(0, 0) +
                result.film.direct().at(0, 0) + result.film.indirect().at(0, 0), 0.0002f,
                "volume paths preserve the AOV identity");
            if (albedo == 0) context.expectNear(beauty.x(), std::exp(-0.7f), 0.012f,
                                               "absorbing sphere matches analytic Beer transmittance");
            // The single-scattering integral over radius and exit direction is derived in tests/README.md.
            context.expectNear(result.film.direct().at(0, 0).x(), albedo * 0.277680f, 0.010f,
                               "one volume scatter contributes exactly once to direct light");
            if (albedo == 1) context.expectNear(beauty.x(), 1, explicit_lighting ? 0.015f : 0.002f,
                                               "conservative medium in uniform illumination conserves energy");
            if (mode == PathSamplingMode::PathScattering) scattering_mean = beauty;
            else context.expectVecNear(beauty, scattering_mean, 0.015f,
                                       "volume estimators agree with the phase-only mean");
        }
    }
}
}  // namespace

int main() {
    nearlighter::test::Context context;
    testRenderer(context);
    testProgressiveRendering(context);
    testPathIntegrator(context);
    testShadowEndpoint(context);
    testTwoBounceMIS(context);
    testMovingEmitterCoverage(context);
    testEstimatorMeans(context);
    testUnsupportedVolumeEmission(context);
    return context.finish("renderer smoke tests");
}
