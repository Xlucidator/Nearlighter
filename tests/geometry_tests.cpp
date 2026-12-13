#include "test_support.h"

#include <nearlighter/base/interval.h>
#include <nearlighter/base/ray.h>
#include <nearlighter/geometry/aabb.h>
#include <nearlighter/geometry/onb.h>
#include <nearlighter/geometry/transform.h>
#include <nearlighter/material/surface/lambertian.h>
#include <nearlighter/math/constants.h>
#include <nearlighter/math/mat4.h>
#include <nearlighter/math/vec4.h>
#include <nearlighter/sampling/sampler.h>
#include <nearlighter/scene/object/primitive.h>
#include <nearlighter/shape/box.h>
#include <nearlighter/shape/mesh.h>
#include <nearlighter/shape/quad.h>
#include <nearlighter/shape/sphere.h>
#include <nearlighter/shape/triangle.h>

#include <cmath>
#include <initializer_list>
#include <memory>

namespace {

constexpr float kTolerance = 1e-5f;

std::shared_ptr<const Material> testMaterial() {
    return std::make_shared<Lambertian>(Color(0.5f, 0.5f, 0.5f));
}

void testONB(nearlighter::test::Context& context) {
    const Vec3f direction(1.0f, 0.0f, 1.0f);
    const ONB basis(direction);

    context.expectVecNear(
        basis.w(), unit_vector(direction), kTolerance,
        "ONB w axis should follow its construction direction");
    context.expectNear(dot(basis.u(), basis.v()), 0.0f, kTolerance,
                       "ONB tangent axes should be orthogonal");
    context.expectVecNear(
        cross(basis.u(), basis.v()), basis.w(), kTolerance,
        "ONB axes should form a right-handed basis");

    const Vec3f local(0.25f, -0.5f, 2.0f);
    context.expectVecNear(
        basis.toParent(local),
        ONB(1e-30f * direction).toParent(local), kTolerance,
        "ONB orientation should not depend on direction length");
    context.expectVecNear(
        basis.toParent(Vec3f(0.0f, 0.0f, 1.0f)), basis.w(), kTolerance,
        "ONB should map the local z axis to its parent-space w axis");

    const ONB near_negative_z(Vec3f(1e-4f, -2e-4f, -1.0f));
    context.expectNear(near_negative_z.u().length(), 1.0f, kTolerance,
                       "ONB u axis should remain unit near negative z");
    context.expectNear(near_negative_z.v().length(), 1.0f, kTolerance,
                       "ONB v axis should remain unit near negative z");
    context.expectNear(
        dot(near_negative_z.u(), near_negative_z.w()), 0.0f, kTolerance,
        "ONB u and w axes should remain orthogonal near negative z");
    context.expectNear(
        dot(near_negative_z.v(), near_negative_z.w()), 0.0f, kTolerance,
        "ONB v and w axes should remain orthogonal near negative z");
    context.expectVecNear(
        cross(near_negative_z.u(), near_negative_z.v()),
        near_negative_z.w(), kTolerance,
        "ONB should remain right-handed near negative z");
}

void testSphere(nearlighter::test::Context& context) {
    const Sphere sphere(Point3f(0.0f, 0.0f, -1.0f), 0.5f);
    ShapeHit hit_record;
    const bool hit = sphere.hit(
        Ray(Point3f(0.0f, 0.0f, 0.0f), Vec3f(0.0f, 0.0f, -1.0f)),
        Interval(0.001f, infinity), hit_record);
    context.expectTrue(hit, "sphere should be hit from outside");
    if (hit) {
        context.expectNear(hit_record.t, 0.5f, kTolerance,
                           "outside sphere hit distance");
        context.expectVecNear(hit_record.point,
                              Point3f(0.0f, 0.0f, -0.5f), kTolerance,
                              "outside sphere local hit point");
        context.expectVecNear(hit_record.geometric_normal,
                              Vec3f(0.0f, 0.0f, 1.0f), kTolerance,
                              "sphere outward geometric normal");
    }

    ShapeHit inside_record;
    const bool inside_hit = sphere.hit(
        Ray(Point3f(0.0f, 0.0f, -1.0f), Vec3f(1.0f, 0.0f, 0.0f)),
        Interval(0.001f, infinity), inside_record);
    context.expectTrue(inside_hit, "sphere should be hit from inside");
    if (inside_hit) {
        context.expectVecNear(inside_record.geometric_normal,
                              Vec3f(1.0f, 0.0f, 0.0f), kTolerance,
                              "Shape preserves outward normal from inside");
    }

    const Point3f offset_inside_origin(0.25f, 0.0f, -1.0f);
    context.expectNear(
        sphere.getPDFValue(offset_inside_origin,
                           Vec3f(0.0f, 1.0f, 0.0f)),
        1.0f / (4.0f * pi), kTolerance,
        "sphere inside-origin PDF should be uniform over all directions");
}

void testQuad(nearlighter::test::Context& context) {
    const Quad quad(Point3f(-1.0f, -1.0f, -1.0f),
                    Vec3f(2.0f, 0.0f, 0.0f),
                    Vec3f(0.0f, 2.0f, 0.0f));
    ShapeHit record;
    const bool hit = quad.hit(
        Ray(Point3f(0.0f, 0.0f, 0.0f), Vec3f(0.0f, 0.0f, -1.0f)),
        Interval(0.001f, infinity), record);
    context.expectTrue(hit, "quad center ray should hit");
    if (hit) {
        context.expectNear(record.t, 1.0f, kTolerance,
                           "quad hit distance");
        context.expectVecNear(record.geometric_normal,
                              Vec3f(0.0f, 0.0f, 1.0f), kTolerance,
                              "quad geometric normal");
        context.expectNear(record.u, 0.5f, kTolerance,
                           "quad u coordinate");
        context.expectNear(record.v, 0.5f, kTolerance,
                           "quad v coordinate");
    }

    ShapeHit miss_record;
    context.expectFalse(
        quad.hit(Ray(Point3f(2.0f, 0.0f, 0.0f),
                     Vec3f(0.0f, 0.0f, -1.0f)),
                 Interval(0.001f, infinity), miss_record),
        "ray outside quad boundary should miss");
}

void testTriangle(nearlighter::test::Context& context) {
    Sampler sampler(0);
    const Triangle triangle(Point3f(0.0f, 0.0f, -1.0f),
                            Point3f(2.0f, 0.0f, -1.0f),
                            Point3f(0.0f, 2.0f, -1.0f));
    ShapeHit record;
    const bool hit = triangle.hit(
        Ray(Point3f(0.5f, 0.5f, 0.0f), Vec3f(0.0f, 0.0f, -1.0f)),
        Interval(0.001f, infinity), record);
    context.expectTrue(hit, "triangle interior ray should hit");
    if (hit) {
        context.expectNear(record.t, 1.0f, kTolerance,
                           "triangle hit distance");
        context.expectNear(record.u, 0.25f, kTolerance,
                           "triangle first barycentric coordinate");
        context.expectNear(record.v, 0.25f, kTolerance,
                           "triangle second barycentric coordinate");
    }

    ShapeHit back_record;
    const bool back_hit = triangle.hit(
        Ray(Point3f(0.5f, 0.5f, -2.0f),
            Vec3f(0.0f, 0.0f, 1.0f)),
        Interval(0.001f, infinity), back_record);
    context.expectTrue(back_hit, "triangle should intersect from both sides");
    if (back_hit) {
        context.expectVecNear(
            back_record.geometric_normal, Vec3f(0.0f, 0.0f, 1.0f),
            kTolerance,
            "Shape should preserve triangle winding orientation");
    }

    ShapeHit miss_record;
    context.expectFalse(
        triangle.hit(Ray(Point3f(1.5f, 1.5f, 0.0f),
                         Vec3f(0.0f, 0.0f, -1.0f)),
                     Interval(0.001f, infinity), miss_record),
        "ray outside triangle boundary should miss");

    context.expectNear(
        triangle.getPDFValue(Point3f(0.5f, 0.5f, 0.0f),
                             Vec3f(0.0f, 0.0f, -1.0f)),
        0.5f, kTolerance, "triangle area-sampling PDF");
    const Vec3f sampled_direction =
        triangle.random(Point3f(0.0f, 0.0f, 0.0f), sampler);
    context.expectTrue(
        sampled_direction.x() >= 0.0f && sampled_direction.y() >= 0.0f &&
            sampled_direction.x() + sampled_direction.y() <= 2.0f &&
            std::fabs(sampled_direction.z() + 1.0f) <= kTolerance,
        "triangle sample should reach its surface");
}

void testTriangleScaleInvariance(nearlighter::test::Context& context) {
    Sampler sampler(0);
    // Both placements give the same two-unit triangle in world space.
    for (const float scale : {1.0f, 1024.0f}) {
        const float side = 2.0f / scale;
        const auto face = std::make_shared<Triangle>(
            Point3f(), Point3f(side, 0, 0), Point3f(0, side, 0));
        const Primitive triangle(face, testMaterial(), Transform::scale(scale));
        for (const float length : {1.0f, 10.0f}) {
            const Ray ray(Point3f(0.5f, 0.5f, 2), Vec3f(0, 0, -length));
            HitRecord record;
            const bool hit = triangle.hit(ray, Interval(0, 3), record, sampler);
            context.expectTrue(hit, "scaling a triangle or ray must preserve a normal hit");
            if (hit) {
                context.expectNear(record.t(), 2.0f / length, kTolerance,
                                   "inverse transforms preserve the world ray parameter");
                context.expectVecNear(record.surface().point, Point3f(0.5f, 0.5f, 0),
                                      kTolerance, "the world hit point is independent of scale");
            }
        }
    }

    // Both rays would intersect inside the triangle at (1.25, 0.25, 0).
    const Triangle triangle(Point3f(), Point3f(2, 0, 0), Point3f(0, 2, 0));
    ShapeHit record;
    for (const float length : {1.0f, 10.0f}) {
        const Ray grazing(Point3f(0.25f, 0.25f, 1e-9f), length * Vec3f(1, 0, -1e-9f));
        context.expectFalse(triangle.hit(grazing, Interval(0, 2), record),
                            "rescaling a nearly parallel ray must preserve angular rejection");
    }
}

void testBox(nearlighter::test::Context& context) {
    Sampler sampler(7);
    const Box box(Point3f(-1.0f, -2.0f, -3.0f),
                  Point3f(1.0f, 2.0f, 3.0f));
    ShapeHit record;
    const bool hit = box.hit(
        Ray(Point3f(0.0f, 0.0f, 5.0f), Vec3f(0.0f, 0.0f, -1.0f)),
        Interval(0.001f, infinity), record);
    context.expectTrue(hit, "box front ray should hit");
    if (hit) {
        context.expectNear(record.t, 2.0f, kTolerance,
                           "box front hit distance");
        context.expectVecNear(record.geometric_normal,
                              Vec3f(0.0f, 0.0f, 1.0f), kTolerance,
                              "box front outward normal");
        context.expectNear(record.u, 0.5f, kTolerance,
                           "box front u coordinate");
        context.expectNear(record.v, 0.5f, kTolerance,
                           "box front v coordinate");
    }

    ShapeHit inside_record;
    context.expectTrue(
        box.hit(Ray(Point3f(0.0f, 0.0f, 0.0f),
                    Vec3f(1.0f, 0.0f, 0.0f)),
                Interval(0.001f, infinity), inside_record),
        "box ray from inside should hit the exit face");
    context.expectVecNear(inside_record.geometric_normal,
                          Vec3f(1.0f, 0.0f, 0.0f), kTolerance,
                          "box inside hit outward normal");

    ShapeHit edge_record;
    context.expectTrue(
        box.hit(Ray(Point3f(1.0f, 0.0f, 5.0f),
                    Vec3f(0.0f, 0.0f, -1.0f)),
                Interval(0.001f, infinity), edge_record),
        "box should accept a parallel ray on a slab boundary");

    const Point3f sampling_origin(0.0f, 0.0f, 5.0f);
    const Vec3f sampling_direction(0.0f, 0.0f, -1.0f);
    const float box_pdf =
        box.getPDFValue(sampling_origin, sampling_direction);
    context.expectNear(box_pdf, 68.0f / 88.0f, kTolerance,
        "box PDF sums near and far surface preimages");
    context.expectNear(
        box.getPDFValue(sampling_origin, 1e-9f * sampling_direction),
        box_pdf, kTolerance,
        "box PDF should not depend on direction length");

    const Vec3f sampled = box.random(sampling_origin, sampler);
    ShapeHit sampled_hit;
    context.expectTrue(
        box.hit(Ray(sampling_origin, sampled),
                Interval(0.001f, infinity), sampled_hit),
        "box sampled direction should reach the surface");
}

void testMesh(nearlighter::test::Context& context) {
    MeshData data;
    data.positions = {
        Point3f(-1.0f, -1.0f, -1.0f),
        Point3f(1.0f, -1.0f, -1.0f),
        Point3f(1.0f, 1.0f, -1.0f),
        Point3f(-1.0f, 1.0f, -1.0f),
    };
    data.texture_coordinates = {
        {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f},
    };
    data.triangles = {{0, 1, 2}, {0, 2, 3}};
    const Mesh mesh(std::move(data), true);

    ShapeHit record;
    const bool hit = mesh.hit(
        Ray(Point3f(0.25f, -0.25f, 0.0f), Vec3f(0.0f, 0.0f, -1.0f)),
        Interval(0.001f, infinity), record);
    context.expectTrue(hit, "mesh local BVH should hit an indexed triangle");
    if (hit) {
        context.expectVecNear(record.shading_normal,
                              Vec3f(0.0f, 0.0f, 1.0f), kTolerance,
                              "generated mesh shading normal");
        context.expectNear(record.u, 0.625f, kTolerance,
                           "interpolated mesh u coordinate");
        context.expectNear(record.v, 0.375f, kTolerance,
                           "interpolated mesh v coordinate");
    }
}

void testInterval(nearlighter::test::Context& context) {
    context.expectTrue(Interval(2.0f, 1.0f).is_null(),
                       "reversed bounds should form an empty interval");
    context.expectFalse(Interval(2.0f, 2.0f).is_null(),
                        "a closed interval with equal endpoints contains one value");
    context.expectFalse(Interval::unit.is_null(),
                        "the unit interval should be nonempty");
}

void testAABB(nearlighter::test::Context& context) {
    const AABB bounds(Point3f(-1.0f, -1.0f, -1.0f),
                      Point3f(1.0f, 1.0f, 1.0f));
    const Ray ray(Point3f(0.0f, 0.0f, -3.0f), Vec3f(0.0f, 0.0f, 1.0f));
    context.expectTrue(bounds.hit(ray, Interval(0.0f, infinity)),
                       "ray through AABB should hit");
    context.expectTrue(bounds.hit(ray, Interval(0.0f, 2.0f)),
                       "AABB entry at the query endpoint should survive clipping");
    context.expectFalse(bounds.hit(ray, Interval(0.0f, std::nextafter(2.0f, 0.0f))),
                        "segment ending just before AABB entry should miss");

    // At this scale both padded faces round back to the plane itself.
    const AABB distant_plane(Point3f(-1.0f, -1.0f, 100000.0f),
                             Point3f(1.0f, 1.0f, 100000.0f));
    context.expectTrue(distant_plane.hit(ray, Interval(0.0f, infinity)),
                       "a planar AABB should remain hittable at large coordinates");

    context.expectFalse(
        bounds.hit(
            Ray(Point3f(2.0f, 0.0f, -3.0f), Vec3f(0.0f, 0.0f, 1.0f)),
            Interval(0.0f, infinity)),
        "parallel ray outside AABB should miss");
    for (float dx : {0.0f, -0.0f}) {
        const Ray parallel(Point3f(1.0f, 0.0f, -3.0f), Vec3f(dx, 0.0f, 1.0f));
        context.expectTrue(bounds.hit(parallel, Interval(0.0f, infinity)),
                           "parallel ray on an AABB boundary should hit for either sign of zero");
    }
}

void testMatrices(nearlighter::test::Context& context) {
    const Mat4d matrix(
        Vec4d(4.0, 0.0, 0.0, 0.0), Vec4d(7.0, 5.0, 0.0, 0.0),
        Vec4d(2.0, 0.0, 3.0, 0.0), Vec4d(3.0, 1.0, 0.0, 2.0));
    const Vec4d vector(1.0, -2.0, 0.5, 3.0);
    const Vec4d product = matrix * vector;
    context.expectTrue(
        std::fabs(product.x()) <= 1e-12 &&
            std::fabs(product.y() + 7.0) <= 1e-12 &&
            std::fabs(product.z() - 1.5) <= 1e-12 &&
            std::fabs(product.w() - 6.0) <= 1e-12,
        "Mat4d should multiply a column vector");
    context.expectTrue(std::fabs(matrix.determinant() - 120.0) <= 1e-12,
                       "Mat4d should compute a general determinant");

    const Mat4d identity = matrix * matrix.inverse();
    bool inverse_matches = true;
    for (std::size_t column = 0; column < 4; ++column) {
        for (std::size_t row = 0; row < 4; ++row) {
            const double expected = row == column ? 1.0 : 0.0;
            inverse_matches = inverse_matches &&
                std::fabs(identity(row, column) - expected) <= 1e-12;
        }
    }
    context.expectTrue(inverse_matches,
                       "Mat4d general inverse should restore identity");
}

void testPrimitiveTransforms(nearlighter::test::Context& context) {
    Sampler sampler(0);

    /* ----- Affine Mapping ----- */
    Mat4f translated_matrix;
    translated_matrix(0, 3) = 2.0f;
    context.expectVecNear(
        Transform(translated_matrix).applyPoint(Point3f(1.0f, 0.0f, 0.0f)),
        Point3f(3.0f, 0.0f, 0.0f), kTolerance,
        "Transform should accept an affine Mat4f");

    context.expectVecNear(
        Transform::rotate(Vec3f(0.0f, 1.0f, 0.0f), 0.5f * pi)
            .applyVector(Vec3f(1.0f, 0.0f, 0.0f)),
        Vec3f(0.0f, 0.0f, -1.0f), kTolerance,
        "Transform should use right-handed column-vector rotation");

    /* ----- Primitive Mapping ----- */
    auto sphere = std::make_shared<Sphere>(
        Point3f(0.0f, 0.0f, -1.0f), 0.5f);
    const Primitive translated(
        sphere, testMaterial(),
        Transform::translate(Vec3f(2.0f, 0.0f, 0.0f)));

    HitRecord translated_record;
    const bool translated_hit = translated.hit(
        Ray(Point3f(2.0f, 0.0f, 0.0f), Vec3f(0.0f, 0.0f, -1.0f)),
        Interval(0.001f, infinity), translated_record, sampler);
    context.expectTrue(translated_hit, "translated Primitive should be hit");
    if (translated_hit) {
        context.expectVecNear(translated_record.surface().point,
                              Point3f(2.0f, 0.0f, -0.5f), kTolerance,
                              "translated Primitive world point");
        context.expectTrue(translated_record.surface().front_face,
                           "Primitive computes world front face");
        context.expectTrue(translated_record.surface().material == &translated.material(),
                           "Primitive binds its Material to HitRecord");
    }

    const Transform composed =
        Transform::translate(Vec3f(0.0f, 0.0f, -2.0f)) *
        Transform::scale(Vec3f(2.0f, 1.0f, 1.0f));
    context.expectVecNear(composed.applyPoint(Point3f(1.0f, 0.0f, 0.0f)),
                          Point3f(2.0f, 0.0f, -2.0f), kTolerance,
                          "Transform composition applies right operand first");

    const Vec3f identity_normal =
        unit_vector(Vec3f(1.0f, 2.0f, 3.0f));
    const Vec3f preserved_normal = Transform().applyNormal(identity_normal);
    context.expectTrue(
        preserved_normal.x() == identity_normal.x() &&
            preserved_normal.y() == identity_normal.y() &&
            preserved_normal.z() == identity_normal.z(),
        "identity Transform preserves an existing unit normal exactly");

    context.expectVecNear(
        Transform::scale(Vec3f(2.0f, 1.0f, 1.0f))
            .applyNormal(unit_vector(Vec3f(1.0f, 1.0f, 0.0f))),
        unit_vector(Vec3f(0.5f, 1.0f, 0.0f)), kTolerance,
        "non-uniform scale uses inverse-transpose normal matrix");

    const Primitive stretched(
        std::make_shared<Sphere>(Point3f(0.0f, 0.0f, 0.0f), 1.0f),
        testMaterial(), Transform::scale(Vec3f(2.0f, 1.0f, 1.0f)));
    const Point3f origin(0.0f, 0.0f, 3.0f);
    const Vec3f direction(0.0f, 0.0f, -1.0f);
    const Sphere local_sphere(Point3f(0.0f, 0.0f, 0.0f), 1.0f);
    context.expectNear(
        stretched.getPDFValue(origin, direction),
        0.5f * local_sphere.getPDFValue(origin, direction), kTolerance,
        "non-uniform scale applies solid-angle PDF Jacobian");

    const Primitive reflected(
        std::make_shared<Quad>(Point3f(-1.0f, -1.0f, -1.0f),
                               Vec3f(2.0f, 0.0f, 0.0f),
                               Vec3f(0.0f, 2.0f, 0.0f)),
        testMaterial(), Transform::scale(Vec3f(-1.0f, 1.0f, 1.0f)));
    HitRecord reflected_record;
    context.expectTrue(
        reflected.hit(
            Ray(Point3f(0.0f, 0.0f, 0.0f),
                Vec3f(0.0f, 0.0f, -1.0f)),
            Interval(0.001f, infinity), reflected_record, sampler),
        "reflected Primitive should remain intersectable");
    context.expectFalse(reflected_record.surface().front_face,
                        "reflection should reverse oriented surface facing");
}
}  // namespace

int main() {
    nearlighter::test::Context context;
    testONB(context);
    testSphere(context);
    testQuad(context);
    testTriangle(context);
    testTriangleScaleInvariance(context);
    testBox(context);
    testMesh(context);
    testInterval(context);
    testAABB(context);
    testMatrices(context);
    testPrimitiveTransforms(context);
    return context.finish("geometry tests");
}
