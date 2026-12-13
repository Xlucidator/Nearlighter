#include "render_worker.h"

#include <nearlighter/scene/scene.h>

#include <chrono>
#include <stdexcept>
#include <utility>

namespace gui {
namespace {

const Image& selectedImage(const Film& film, FilmAOV layer) {
    switch (layer) {
        case FilmAOV::Beauty: return film.beauty();
        case FilmAOV::Emission: return film.emission();
        case FilmAOV::Direct: return film.direct();
        case FilmAOV::Indirect: return film.indirect();
        case FilmAOV::Variance: return film.variance();
        case FilmAOV::StandardError: return film.standardError();
        default: throw std::invalid_argument("Select a single Film layer");
    }
}

}  // namespace

RenderWorker::RenderWorker(std::shared_ptr<const Scene> scene, RenderSettings settings,
                           RenderControls controls)
    : controls_(controls), thread_([this, scene = std::move(scene), settings] {
        try {
            if (!scene) throw std::invalid_argument("Render worker requires a scene");
            run(*scene, settings);
        } catch (...) {
            std::lock_guard<std::mutex> lock(mutex_);
            failure_ = std::current_exception();
        }
    }) {}

RenderWorker::~RenderWorker() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_one();
    thread_.join();
}

std::shared_ptr<const Preview> RenderWorker::update(RenderControls controls) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (failure_) std::rethrow_exception(failure_);
    if (controls.paused != controls_.paused || controls.target_spp != controls_.target_spp ||
        controls.layer != controls_.layer) {
        controls_ = controls;
        wake_.notify_one();
    }
    return latest_;
}

void RenderWorker::run(const Scene& scene, RenderSettings settings) {
    using Clock = std::chrono::steady_clock;
    auto session = Renderer(settings).start(scene);
    auto next_preview = Clock::now();

    std::unique_lock<std::mutex> lock(mutex_);
    while (!stopping_) {
        const bool running = !controls_.paused &&
            (controls_.target_spp == 0 || session.completedSPP() < controls_.target_spp);
        const FilmAOV layer = controls_.layer;
        const auto samples = session.stats().counters.sample_count;
        const bool changed = !latest_ || latest_->stats.counters.sample_count != samples;

        // Publish pending rows immediately on pause or completion, including a partial first pass.
        if ((latest_ && latest_->layer != layer) ||
            (changed && (!running || (samples > 0 && Clock::now() >= next_preview)))) {
            lock.unlock();
            auto preview = std::make_shared<Preview>(Preview{
                selectedImage(session.film(), layer), layer, session.stats(),
                session.completedSPP(), session.completedRows()});
            next_preview = Clock::now() + std::chrono::milliseconds(100);
            lock.lock();
            latest_ = std::move(preview);
        } else if (running) {
            // Bound input latency without copying the Film or holding the UI lock during tracing.
            lock.unlock();
            session.renderPass(4);
            lock.lock();
        } else {
            wake_.wait(lock);
        }
    }
}

}  // namespace gui
