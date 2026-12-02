#include "image_loader.h"
#include "platform.h"
#include "vita_config.h"

#include <exception>
#include <new>

ImageLoader::~ImageLoader() {
    shutdown();
}

void ImageLoader::start(int num_threads) {
    if (running_) return;
    running_ = true;
    if (num_threads < 1) num_threads = 1;

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    // Ensure plenty of stack for libpng / stb_image on PS Vita
    pthread_attr_setstacksize(&attr, fh_config::kImageLoaderStackBytes);

    for (int i = 0; i < num_threads; ++i) {
        pthread_t tid{};
        if (pthread_create(&tid, &attr, &ImageLoader::worker_trampoline, this) == 0) {
            threads_.push_back(tid);
        }
    }
    pthread_attr_destroy(&attr);
    platform::log_info("ImageLoader started (%u worker threads)", static_cast<unsigned>(threads_.size()));
}

void ImageLoader::shutdown() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!running_) return;
        running_ = false;
        queue_.clear();
    }
    cv_.notify_all();
    for (pthread_t tid : threads_) {
        pthread_join(tid, nullptr);
    }
    threads_.clear();
    std::lock_guard<std::mutex> lock(mu_);
    completed_.clear();
}

int ImageLoader::enqueue(const std::string& rel_path, const std::string& full_path) {
    int id = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        id = next_req_id_++;
        queue_.push_back(Job{id, rel_path, full_path});
    }
    cv_.notify_one();
    return id;
}

std::vector<ImageLoader::Result> ImageLoader::drain_completed() {
    std::vector<Result> out;
    std::lock_guard<std::mutex> lock(mu_);
    if (!completed_.empty()) {
        out.swap(completed_);
    }
    return out;
}

void* ImageLoader::worker_trampoline(void* arg) {
    static_cast<ImageLoader*>(arg)->worker_loop();
    return nullptr;
}

void ImageLoader::worker_loop() {
    while (true) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(mu_);
            cv_.wait(lock, [this]() { return !running_ || !queue_.empty(); });
            if (!running_ && queue_.empty()) return;
            job = std::move(queue_.front());
            queue_.pop_front();
        }

        double t0 = platform::now_ms();
        std::unique_ptr<Canvas2D> canvas;
        try {
            canvas = std::make_unique<Canvas2D>(0, 0);
            if (!canvas->load_from_image_file(job.full_path)) {
                platform::log_error("ImageLoader: failed to load %s (full=%s)", job.rel_path.c_str(), job.full_path.c_str());
                canvas.reset();
            }
        } catch (const std::bad_alloc&) {
            platform::log_error("ImageLoader: OOM loading %s", job.rel_path.c_str());
            canvas.reset();
        } catch (const std::exception& e) {
            platform::log_error("ImageLoader: exception loading %s: %s", job.rel_path.c_str(), e.what());
            canvas.reset();
        }
        double dt = platform::now_ms() - t0;

        {
            std::lock_guard<std::mutex> lock(mu_);
            if (running_) {
                completed_.push_back(Result{job.req_id, std::move(job.rel_path), std::move(canvas), dt});
            }
        }
    }
}
