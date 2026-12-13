#ifndef NEARLIGHTER_GUI_RENDER_WORKER_H
#define NEARLIGHTER_GUI_RENDER_WORKER_H

#include <nearlighter/render/renderer.h>

#include <condition_variable>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <thread>

namespace gui {

/** Live controls that do not change the sampled light distribution. */
struct RenderControls {
    bool paused = false;
    std::uint64_t target_spp = 0;  // Zero keeps sampling until stopped.
    FilmAOV layer = FilmAOV::Beauty;
};

/** One linear image and the counters at exactly the same sample boundary. */
struct Preview {
    Image image;
    FilmAOV layer;
    RenderStats stats;
    std::uint64_t spp;
    int rows;
};

/** Owns one render thread. Destruction cancels the job and joins the thread. */
class RenderWorker {
public:
    RenderWorker(std::shared_ptr<const Scene> scene, RenderSettings settings, RenderControls controls);
    ~RenderWorker();

    /** Submit live controls and take the latest snapshot, or rethrow a worker failure. */
    std::shared_ptr<const Preview> update(RenderControls controls);

private:
    void run(const Scene& scene, RenderSettings settings);

    std::mutex mutex_;
    std::condition_variable wake_;
    RenderControls controls_;
    bool stopping_ = false;
    std::shared_ptr<const Preview> latest_;
    std::exception_ptr failure_;
    std::thread thread_;
};

}  // namespace gui

#endif  // NEARLIGHTER_GUI_RENDER_WORKER_H
