#pragma once

#include "audio.h"
#include "canvas2d.h"
#include "renderer.h"

#include "quickjs.h"

#include <memory>
#include <string>
#include <unordered_map>

class JsRuntime {
public:
    JsRuntime(Renderer& renderer, AudioEngine& audio);
    ~JsRuntime();

    bool init();
    void shutdown();

    bool eval_file(const std::string& full_path, const std::string& display_name = "");
    bool eval_string(const std::string& code, const std::string& filename);

    void tick_frame(double now_ms);
    void dispatch_key(bool is_down, int key_code);
    void dispatch_pointer(const std::string& type, int x, int y);
    void trigger_onload();

    Canvas2D* get_canvas(int id);
    int create_canvas(int w, int h);
    void destroy_canvas(int id);
    size_t canvas_count() const { return canvases_.size(); }
    size_t canvas_bytes() const;

    Renderer& renderer() { return renderer_; }
    AudioEngine& audio() { return audio_; }

private:
    void install_native_bindings();
    void dump_exception();

    Renderer& renderer_;
    AudioEngine& audio_;
    JSRuntime* rt_ = nullptr;
    JSContext* ctx_ = nullptr;

    int next_canvas_id_ = 1;
    std::unordered_map<int, std::unique_ptr<Canvas2D>> canvases_;
};
