#include "test_support.h"
#include "gui/render_worker.h"

#include <nearlighter/scene/scene.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <thread>

namespace {

/** Wait for the requested state, independent of worker scheduling or preview rate. */
std::shared_ptr<const gui::Preview> waitForPreview(gui::RenderWorker& worker,
                                                   gui::RenderControls controls,
                                                   std::uint64_t spp) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    do {
        auto frame = worker.update(controls);
        if (frame && frame->layer == controls.layer && frame->spp == spp && frame->rows == 0) {
            return frame;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < deadline);
    throw std::runtime_error("Timed out waiting for a render snapshot");
}

}  // namespace

int main() {
    nearlighter::test::Context context;
    RenderSettings settings;
    settings.image_width = 9;
    settings.image_height = 7;
    settings.aovs = FilmAOV::All;
    const Color sky(0.25f, 0.5f, 1.0f);
    auto scene = std::make_shared<Scene>("sky", Camera(), settings, sky, LinearAggregate());
    gui::RenderControls controls{true, 1, FilmAOV::Beauty};
    gui::RenderWorker worker(scene, settings, controls);
    scene.reset();
    const auto initial = waitForPreview(worker, controls, 0);
    controls.paused = false;
    const auto first = waitForPreview(worker, controls, 1);
    context.expectVecNear(first->image.at(8, 6), sky, 0, "first pass publishes the last row");

    controls.paused = true;
    controls.target_spp = 4;
    controls.layer = FilmAOV::Direct;
    const auto direct = waitForPreview(worker, controls, 1);
    context.expectVecNear(direct->image.at(8, 6), Color(), 0, "a paused job can change layers");
    controls.paused = false;
    const auto last = waitForPreview(worker, controls, 4);
    context.expectTrue(first->stats.counters.camera_rays == 63 && direct->stats.counters.camera_rays == 63 &&
                           last->stats.counters.camera_rays == 252,
                       "raising a target preserves the exact sample budget");
    context.expectVecNear(initial->image.at(8, 6), Color(), 0, "prior snapshots stay immutable");

    controls.layer = FilmAOV::Emission;
    const auto emission = waitForPreview(worker, controls, 4);
    context.expectVecNear(emission->image.at(8, 6), sky, 0, "completed jobs still publish selected layers");
    controls.layer = FilmAOV::StandardError;
    const auto error = waitForPreview(worker, controls, 4);
    context.expectVecNear(error->image.at(8, 6), Color(), 0, "constant radiance has zero standard error");
    context.expectTrue(error->stats.counters.camera_rays == 252, "changing layers preserves the completed job");
    return context.finish("render worker");
}
