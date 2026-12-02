#include "hermes/runtime.h"
#include "hermes/bindings_internal.h"
#include "platform.h"
#include "vita_config.h"

#include <hermes/hermes.h>
#include <hermes/Public/GCConfig.h>
#include <hermes/Public/RuntimeConfig.h>
#include <jsi/jsi.h>

extern "C" {
struct SHUnit;
typedef SHUnit* (*FhAotCreator)(void);
FhAotCreator fh_find_aot_unit(const char* rel_path);
}

namespace jsi = facebook::jsi;

JsRuntime::JsRuntime(Renderer& renderer, AudioEngine& audio)
    : renderer_(renderer), audio_(audio) {}

JsRuntime::~JsRuntime() {
    shutdown();
}

bool JsRuntime::init() {
    auto cfg_builder = ::hermes::vm::RuntimeConfig::Builder()
                           .withMicrotaskQueue(true);
#ifdef PLATFORM_VITA
    // Keep Hermes heap bounded inside Vita's 200 MB newlib heap so memalign(4 MB, 4 MB)
    // always succeeds alongside Canvas2D and battle sprites.
    //
    // Init == max on purpose. main.cpp already reserves the whole 64 MB as a dedicated
    // sceKernelAllocMemBlock pool before vitaGL/SDL2 start (so HadesGC's 4 MB-aligned
    // segments never fragment newlib's heap), so a smaller initial size does not save any
    // memory -- it only makes the GC collect against a lower threshold and grow the heap in
    // 4 MB steps during play, which costs collections we have already paid the address space
    // for. Sizing the heap to the pool up front trades nothing for fewer collections.
    auto gc_cfg = ::hermes::vm::GCConfig::Builder()
                      .withInitHeapSize(fh_config::kHermesHeapBytes)
                      .withMaxHeapSize(fh_config::kHermesHeapBytes)
                      .build();
    cfg_builder.withGCConfig(gc_cfg);
#endif
    rt_ = facebook::hermes::makeHermesRuntime(cfg_builder.build());
    if (!rt_) {
        platform::log_error("makeHermesRuntime returned NULL");
        return false;
    }

    platform::log_info("Static Hermes runtime initialized");
    image_loader_.start(fh_config::kImageLoaderThreads);
    install_native_bindings();
    return true;
}

void JsRuntime::shutdown() {
    shutting_down_ = true;
    image_loader_.shutdown();
    if (rt_) {
        platform::log_info("Static Hermes shutdown (AOT units executed: %d)", aot_units_loaded_);
        rt_.reset();
    }
    canvases_.clear();
}

void JsRuntime::install_native_bindings() {
    jsi::Runtime& rt = *rt_;
    jsi::Object native(rt);

    fh_jsi::install_fs_bindings(rt, native, this);
    fh_jsi::install_canvas_bindings(rt, native, this);
    fh_jsi::install_render_bindings(rt, native, this);
    fh_jsi::install_audio_bindings(rt, native, this);

    rt.global().setProperty(rt, "__native", std::move(native));
}

bool JsRuntime::eval_script_from_js(const std::string& rel_path) {
    if (eval_depth_ > 0) {
        // Defer AOT SHUnit execution until top-level so evaluateSHUnit is never called re-entrantly
        pending_scripts_.push_back(rel_path);
        return true;
    }
    std::string full = platform::resolve_game_path(rel_path);
    return eval_file(full, rel_path);
}

bool JsRuntime::eval_string(const std::string& code, const std::string& filename) {
    if (!rt_) return false;
    try {
        rt_->evaluateJavaScript(std::make_shared<jsi::StringBuffer>(code), filename);
        rt_->drainMicrotasks();
        return true;
    } catch (const jsi::JSError& e) {
        platform::log_error("Uncaught JS exception in %s: %s", filename.c_str(), e.getMessage().c_str());
        if (!e.getStack().empty()) {
            platform::log_error("%s", e.getStack().c_str());
        }
        return false;
    } catch (const jsi::JSIException& e) {
        platform::log_error("JSI exception in %s: %s", filename.c_str(), e.what());
        return false;
    }
}

bool JsRuntime::eval_file(const std::string& full_path, const std::string& display_name) {
    if (!rt_) return false;
    const std::string& key = display_name.empty() ? full_path : display_name;

    bool ok = false;
    eval_depth_++;
    double t_eval0 = platform::now_ms();
    bool is_aot = false;
    if (FhAotCreator creator = fh_find_aot_unit(key.c_str())) {
        is_aot = true;
        try {
            rt_->evaluateSHUnit(creator);
            rt_->drainMicrotasks();
            aot_units_loaded_++;
            ok = true;
        } catch (const jsi::JSError& e) {
            platform::log_error("Uncaught JS exception in AOT %s: %s", key.c_str(), e.getMessage().c_str());
            if (!e.getStack().empty()) {
                platform::log_error("%s", e.getStack().c_str());
            }
        } catch (const jsi::JSIException& e) {
            platform::log_error("JSI exception in AOT %s: %s", key.c_str(), e.what());
        }
    } else {
        std::string code;
        if (!platform::read_file_text(full_path, code)) {
            platform::log_error("Failed to read JS file: %s", full_path.c_str());
        } else {
            ok = eval_string(code, key);
        }
    }
    double t_eval_dt = platform::now_ms() - t_eval0;
    if (t_eval_dt >= 25.0) {
        platform::log_info("[BootProf] eval_file(%s, %s)=%.1fms",
                           key.c_str(), is_aot ? "AOT" : "JS", t_eval_dt);
    }
    eval_depth_--;

    // Flush any scripts deferred during re-entrant __native.evalScript() at top-level
    while (eval_depth_ == 0 && !pending_scripts_.empty()) {
        std::string rel = std::move(pending_scripts_.front());
        pending_scripts_.erase(pending_scripts_.begin());
        try {
            jsi::Runtime& rt = *rt_;
            jsi::Value docVal = rt.global().getProperty(rt, "document");
            if (docVal.isObject()) {
                jsi::Object curScript(rt);
                curScript.setProperty(rt, "src", jsi::String::createFromUtf8(rt, rel));
                docVal.asObject(rt).setProperty(rt, "currentScript", std::move(curScript));
            }
        } catch (...) {}

        std::string full = platform::resolve_game_path(rel);
        if (!eval_file(full, rel)) {
            ok = false;
        }

        try {
            jsi::Runtime& rt = *rt_;
            jsi::Value docVal = rt.global().getProperty(rt, "document");
            if (docVal.isObject()) {
                docVal.asObject(rt).setProperty(rt, "currentScript", jsi::Value::null());
            }
        } catch (...) {}
    }

    return ok;
}

void JsRuntime::trigger_onload() {
    eval_string("if (typeof window.__triggerOnload === 'function') window.__triggerOnload();", "<onload>");
}

void JsRuntime::flush_loaded_images() {
    auto results = image_loader_.drain_completed();
    if (results.empty() || !rt_) return;

    jsi::Runtime& rt = *rt_;
    jsi::Value cbVal = rt.global().getProperty(rt, "__onImageLoaded");
    if (!cbVal.isObject() || !cbVal.asObject(rt).isFunction(rt)) return;
    jsi::Function cb = cbVal.asObject(rt).asFunction(rt);

    for (auto& r : results) {
        if (r.canvas) {
            int w = r.canvas->width();
            int h = r.canvas->height();
            if (r.decode_ms > 150.0) {
                platform::log_info("Slow async image load: %s (%dx%d) took %.0f ms",
                                   r.rel_path.c_str(), w, h, r.decode_ms);
            }
            int id = adopt_canvas(std::move(r.canvas));
            cb.call(rt, jsi::Value(r.req_id), jsi::Value(id), jsi::Value(w), jsi::Value(h));
        } else {
            cb.call(rt, jsi::Value(r.req_id), jsi::Value(0), jsi::Value(0), jsi::Value(0));
        }
    }

#ifdef PLATFORM_VITA
    // Keep file-backed CPU image buffers bounded in Newlib heap: any image not yet drawn
    // (preloaded/reserved/culled) will reload transparently from game.pak on first draw.
    if (canvas_bytes() > fh_config::kVitaMaxCanvasCpuBytes) {
        unload_file_backed_cpu_pixels();
    }
#endif
}

void JsRuntime::tick_frame(double now_ms) {
    if (!rt_) return;
    try {
        flush_loaded_images();
        jsi::Runtime& rt = *rt_;
        jsi::Value fnVal = rt.global().getProperty(rt, "__tickFrame");
        if (fnVal.isObject() && fnVal.asObject(rt).isFunction(rt)) {
            fnVal.asObject(rt).asFunction(rt).call(rt, jsi::Value(now_ms));
        }
        rt_->drainMicrotasks();
    } catch (const jsi::JSError& e) {
        platform::log_error("Uncaught JS exception in __tickFrame: %s", e.getMessage().c_str());
        if (!e.getStack().empty()) {
            platform::log_error("%s", e.getStack().c_str());
        }
    } catch (const jsi::JSIException& e) {
        platform::log_error("JSI exception in __tickFrame: %s", e.what());
    }
}

void JsRuntime::dispatch_key(bool is_down, int key_code) {
    if (!rt_) return;
    try {
        jsi::Runtime& rt = *rt_;
        jsi::Value fnVal = rt.global().getProperty(rt, "__dispatchKey");
        if (fnVal.isObject() && fnVal.asObject(rt).isFunction(rt)) {
            fnVal.asObject(rt).asFunction(rt).call(rt, jsi::Value(is_down), jsi::Value(key_code));
        }
    } catch (const jsi::JSError& e) {
        platform::log_error("Uncaught JS exception in __dispatchKey: %s", e.getMessage().c_str());
    } catch (const jsi::JSIException& e) {
        platform::log_error("JSI exception in __dispatchKey: %s", e.what());
    }
}

void JsRuntime::dispatch_pointer(const std::string& type, int x, int y) {
    if (!rt_) return;
    try {
        jsi::Runtime& rt = *rt_;
        jsi::Value fnVal = rt.global().getProperty(rt, "__dispatchPointer");
        if (fnVal.isObject() && fnVal.asObject(rt).isFunction(rt)) {
            fnVal.asObject(rt).asFunction(rt).call(
                rt,
                jsi::String::createFromUtf8(rt, type),
                jsi::Value(x),
                jsi::Value(y));
        }
    } catch (const jsi::JSError& e) {
        platform::log_error("Uncaught JS exception in __dispatchPointer: %s", e.getMessage().c_str());
    } catch (const jsi::JSIException& e) {
        platform::log_error("JSI exception in __dispatchPointer: %s", e.what());
    }
}

int JsRuntime::create_canvas(int w, int h) {
    int id = next_canvas_id_++;
    canvases_[id] = std::make_unique<Canvas2D>(w, h);
    return id;
}

int JsRuntime::adopt_canvas(std::unique_ptr<Canvas2D> canvas) {
    int id = next_canvas_id_++;
    canvases_[id] = std::move(canvas);
    return id;
}

Canvas2D* JsRuntime::get_canvas(int id) {
    auto it = canvases_.find(id);
    return it != canvases_.end() ? it->second.get() : nullptr;
}

void JsRuntime::destroy_canvas(int id) {
    if (!shutting_down_) {
        renderer_.release_texture(id);
    }
    canvases_.erase(id);
}

size_t JsRuntime::canvas_bytes() const {
    size_t total = 0;
    for (const auto& kv : canvases_) {
        if (kv.second) {
            total += kv.second->byte_size();
        }
    }
    return total;
}

void JsRuntime::canvas_memory_breakdown(size_t& mut_bytes, size_t& file_bytes,
                                        size_t& mut_count, size_t& file_count) const {
    mut_bytes = 0;
    file_bytes = 0;
    mut_count = 0;
    file_count = 0;
    for (const auto& kv : canvases_) {
        if (!kv.second) continue;
        if (kv.second->is_file_backed()) {
            file_bytes += kv.second->byte_size();
            ++file_count;
        } else {
            mut_bytes += kv.second->byte_size();
            ++mut_count;
        }
    }
}

size_t JsRuntime::unload_file_backed_cpu_pixels() {
    size_t freed = 0;
    for (auto& kv : canvases_) {
        if (kv.second && kv.second->is_file_backed()) {
            size_t sz = kv.second->byte_size();
            if (sz > 0) {
                kv.second->unload_cpu_pixels();
                freed += sz;
            }
        }
    }
    return freed;
}
