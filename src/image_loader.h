#pragma once

#include "canvas2d.h"

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <string>
#include <vector>

class ImageLoader {
public:
    struct Result {
        int req_id = 0;
        std::string rel_path;
        std::unique_ptr<Canvas2D> canvas;
        double decode_ms = 0.0;
    };

    ImageLoader() = default;
    ~ImageLoader();

    void start(int num_threads = 2);
    void shutdown();

    int enqueue(const std::string& rel_path, const std::string& full_path);
    std::vector<Result> drain_completed();

private:
    struct Job {
        int req_id = 0;
        std::string rel_path;
        std::string full_path;
    };

    static void* worker_trampoline(void* arg);
    void worker_loop();

    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Job> queue_;
    std::vector<Result> completed_;
    std::vector<pthread_t> threads_;
    int next_req_id_ = 1;
    bool running_ = false;
};
