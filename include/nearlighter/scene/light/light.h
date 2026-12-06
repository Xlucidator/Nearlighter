#ifndef NEARLIGHTER_SCENE_LIGHT_LIGHT_H
#define NEARLIGHTER_SCENE_LIGHT_LIGHT_H

#include <nearlighter/base/color.h>
#include <nearlighter/render/hit/hit_record.h>

#include <optional>

class Sampler;

/**
 * Incident Light Sample
 *
 * Sample contract:
 * - incoming is a world-space unit direction from the reference toward the light.
 * - radiance travels toward the reference, opposite to incoming.
 * - radiance excludes occlusion by other scene objects.
 * - pdf is a solid-angle density conditioned on selecting this light.
 * - A finite endpoint_t is the positive hit parameter on reference.spawnRay(incoming, time).
 * - The environment has endpoint_t = positive infinity.
 */
struct LightSample {
    Color radiance;
    Vec3f incoming;
    float pdf = 0.0f;
    float endpoint_t = 0.0f;
};

/** Incident Radiance Sampling */
class Light {
public:
    virtual ~Light() = default;

    /**
     * Incident Illumination at a Reference Point
     *
     * The caller checks visibility and combines the PDF with light selection.
     * @param reference Receiving surface or volume point whose illumination is sampled.
     * @param time Scene time for the sampled geometry query.
     * @param sampler Random source for direction selection.
     * @return A sample toward this light, or nullopt when no sample is available.
     */
    virtual std::optional<LightSample> sampleLi(
        const HitRecord& reference, float time,
        Sampler& sampler) const = 0;

    /** Conditional solid-angle density for a world-space unit direction. */
    virtual float PDFLi(const HitRecord& reference,
                        const Vec3f& incoming) const = 0;
};

#endif  // NEARLIGHTER_SCENE_LIGHT_LIGHT_H
