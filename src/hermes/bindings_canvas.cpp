#include "hermes/bindings_internal.h"
#include "platform.h"

#include <cstring>
#include <memory>
#include <vector>

namespace mv_jsi {

namespace {

class CanvasHandleState : public jsi::NativeState {
public:
    CanvasHandleState(JsRuntime* rt, int id) : rt_(rt), id_(id) {}
    ~CanvasHandleState() override {
        if (rt_ && id_ > 0) {
            rt_->destroy_canvas(id_);
        }
    }

private:
    JsRuntime* rt_;
    int id_;
};

} // namespace

void install_canvas_bindings(jsi::Runtime& rt, jsi::Object& native, JsRuntime* self) {
    bind_fn(rt, native, "canvasStats", 0, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value*, size_t) -> jsi::Value {
        jsi::Object obj(rt);
        obj.setProperty(rt, "count", static_cast<int>(self->canvas_count()));
        obj.setProperty(rt, "mb", static_cast<double>(self->canvas_bytes()) / (1024.0 * 1024.0));
        return obj;
    });

    bind_fn(rt, native, "canvasUnloadCpu", 0, [self](jsi::Runtime&, const jsi::Value&, const jsi::Value*, size_t) -> jsi::Value {
        size_t freed = self->unload_file_backed_cpu_pixels();
        return jsi::Value(static_cast<double>(freed) / (1024.0 * 1024.0));
    });

    bind_fn(rt, native, "canvasCreateHandle", 1, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        int id = count >= 1 ? to_i32(rt, args[0], 0) : 0;
        jsi::Object obj(rt);
        obj.setNativeState(rt, std::make_shared<CanvasHandleState>(self, id));
        return obj;
    });

    bind_fn(rt, native, "canvasCreate", 2, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        int w = count >= 1 ? to_i32(rt, args[0], 1) : 1;
        int h = count >= 2 ? to_i32(rt, args[1], 1) : 1;
        return jsi::Value(self->create_canvas(w, h));
    });

    bind_fn(rt, native, "canvasDestroy", 1, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count >= 1) self->destroy_canvas(to_i32(rt, args[0]));
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "canvasResize", 3, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 3) return jsi::Value::undefined();
        if (auto* c = self->get_canvas(to_i32(rt, args[0]))) {
            c->resize(to_i32(rt, args[1]), to_i32(rt, args[2]));
        }
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "canvasLoadImage", 1, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 1) return jsi::Value::null();
        std::string rel = to_str(rt, args[0]);
        std::string full = platform::resolve_game_path(rel);
        double t0 = platform::now_ms();
        int id = self->create_canvas(0, 0);
        auto* c = self->get_canvas(id);
        if (!c || !c->load_from_image_file(full)) {
            self->destroy_canvas(id);
            return jsi::Value::null();
        }
        double dt = platform::now_ms() - t0;
        if (dt > 150.0) {
            platform::log_info("Slow image load: %s (%dx%d) took %.0f ms",
                               rel.c_str(), c->width(), c->height(), dt);
        }
        jsi::Object res(rt);
        res.setProperty(rt, "id", id);
        res.setProperty(rt, "width", c->width());
        res.setProperty(rt, "height", c->height());
        return res;
    });

    bind_fn(rt, native, "canvasLoadImageAsync", 1, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 1) return jsi::Value(0);
        std::string rel = to_str(rt, args[0]);
        if (rel.empty()) return jsi::Value(0);
        std::string full = platform::resolve_game_path(rel);
        return jsi::Value(self->image_loader().enqueue(rel, full));
    });

    bind_fn(rt, native, "canvasSave", 1, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count >= 1) if (auto* c = self->get_canvas(to_i32(rt, args[0]))) c->save();
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "canvasRestore", 1, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count >= 1) if (auto* c = self->get_canvas(to_i32(rt, args[0]))) c->restore();
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "canvasSetState", 3, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 3) return jsi::Value::undefined();
        auto* c = self->get_canvas(to_i32(rt, args[0]));
        if (!c) return jsi::Value::undefined();
        std::string key = to_str(rt, args[1]);
        if (key == "fillStyle") c->set_fill_color(to_str(rt, args[2]));
        else if (key == "strokeStyle") c->set_stroke_color(to_str(rt, args[2]));
        else if (key == "globalAlpha") c->set_global_alpha(static_cast<float>(to_num(rt, args[2], 1.0)));
        else if (key == "lineWidth") c->set_line_width(static_cast<float>(to_num(rt, args[2], 1.0)));
        else if (key == "font") c->set_font(to_str(rt, args[2]));
        else if (key == "textAlign") c->set_text_align(to_str(rt, args[2]));
        else if (key == "textBaseline") c->set_text_baseline(to_str(rt, args[2]));
        else if (key == "globalCompositeOperation") c->set_composite(to_str(rt, args[2]));
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "canvasSetGradient", 9, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 9) return jsi::Value::undefined();
        auto* c = self->get_canvas(to_i32(rt, args[0]));
        if (!c) return jsi::Value::undefined();
        Gradient g;
        g.is_radial = to_bool(rt, args[1]);
        g.x0 = static_cast<float>(to_num(rt, args[2]));
        g.y0 = static_cast<float>(to_num(rt, args[3]));
        g.r0 = static_cast<float>(to_num(rt, args[4]));
        g.x1 = static_cast<float>(to_num(rt, args[5]));
        g.y1 = static_cast<float>(to_num(rt, args[6]));
        g.r1 = static_cast<float>(to_num(rt, args[7]));

        if (args[8].isObject()) {
            jsi::Object arrObj = args[8].asObject(rt);
            if (arrObj.isArray(rt)) {
                jsi::Array arr = arrObj.asArray(rt);
                size_t len = arr.size(rt);
                for (size_t i = 0; i < len; ++i) {
                    jsi::Value itemVal = arr.getValueAtIndex(rt, i);
                    if (itemVal.isObject() && itemVal.asObject(rt).isArray(rt)) {
                        jsi::Array item = itemVal.asObject(rt).asArray(rt);
                        float off = static_cast<float>(to_num(rt, item.getValueAtIndex(rt, 0)));
                        std::string col = to_str(rt, item.getValueAtIndex(rt, 1));
                        g.stops.push_back({off, Canvas2D::parse_css_color(col)});
                    }
                }
            }
        }
        c->set_fill_gradient(g);
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "canvasClearRect", 5, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 5) return jsi::Value::undefined();
        if (auto* c = self->get_canvas(to_i32(rt, args[0]))) {
            c->clear_rect(static_cast<float>(to_num(rt, args[1])),
                          static_cast<float>(to_num(rt, args[2])),
                          static_cast<float>(to_num(rt, args[3])),
                          static_cast<float>(to_num(rt, args[4])));
        }
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "canvasFillRect", 5, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 5) return jsi::Value::undefined();
        if (auto* c = self->get_canvas(to_i32(rt, args[0]))) {
            c->fill_rect(static_cast<float>(to_num(rt, args[1])),
                         static_cast<float>(to_num(rt, args[2])),
                         static_cast<float>(to_num(rt, args[3])),
                         static_cast<float>(to_num(rt, args[4])));
        }
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "canvasStrokeRect", 5, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 5) return jsi::Value::undefined();
        if (auto* c = self->get_canvas(to_i32(rt, args[0]))) {
            c->stroke_rect(static_cast<float>(to_num(rt, args[1])),
                           static_cast<float>(to_num(rt, args[2])),
                           static_cast<float>(to_num(rt, args[3])),
                           static_cast<float>(to_num(rt, args[4])));
        }
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "canvasFillCircle", 4, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 4) return jsi::Value::undefined();
        if (auto* c = self->get_canvas(to_i32(rt, args[0]))) {
            c->fill_circle(static_cast<float>(to_num(rt, args[1])),
                           static_cast<float>(to_num(rt, args[2])),
                           static_cast<float>(to_num(rt, args[3])));
        }
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "canvasDrawImage", 10, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 10) return jsi::Value::undefined();
        auto* dst = self->get_canvas(to_i32(rt, args[0]));
        auto* src = self->get_canvas(to_i32(rt, args[1]));
        if (dst && src) {
            dst->draw_image(*src,
                            static_cast<float>(to_num(rt, args[2])),
                            static_cast<float>(to_num(rt, args[3])),
                            static_cast<float>(to_num(rt, args[4])),
                            static_cast<float>(to_num(rt, args[5])),
                            static_cast<float>(to_num(rt, args[6])),
                            static_cast<float>(to_num(rt, args[7])),
                            static_cast<float>(to_num(rt, args[8])),
                            static_cast<float>(to_num(rt, args[9])));
        }
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "canvasMeasureText", 2, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 2) return jsi::Value(0.0);
        auto* c = self->get_canvas(to_i32(rt, args[0]));
        if (!c) return jsi::Value(0.0);
        return jsi::Value(static_cast<double>(c->measure_text(to_str(rt, args[1]))));
    });

    bind_fn(rt, native, "canvasFillText", 5, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 4) return jsi::Value::undefined();
        if (auto* c = self->get_canvas(to_i32(rt, args[0]))) {
            float mw = count >= 5 ? static_cast<float>(to_num(rt, args[4], -1.0)) : -1.0f;
            c->fill_text(to_str(rt, args[1]),
                         static_cast<float>(to_num(rt, args[2])),
                         static_cast<float>(to_num(rt, args[3])),
                         mw);
        }
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "canvasStrokeText", 5, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 4) return jsi::Value::undefined();
        if (auto* c = self->get_canvas(to_i32(rt, args[0]))) {
            float mw = count >= 5 ? static_cast<float>(to_num(rt, args[4], -1.0)) : -1.0f;
            c->stroke_text(to_str(rt, args[1]),
                           static_cast<float>(to_num(rt, args[2])),
                           static_cast<float>(to_num(rt, args[3])),
                           mw);
        }
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "canvasGetImageData", 5, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 5) return jsi::Value::null();
        auto* c = self->get_canvas(to_i32(rt, args[0]));
        if (!c) return jsi::Value::null();
        std::vector<uint8_t> data;
        c->get_image_data(to_i32(rt, args[1]), to_i32(rt, args[2]),
                          to_i32(rt, args[3]), to_i32(rt, args[4]), data);

        jsi::Function u8c_ctor = rt.global().getPropertyAsFunction(rt, "Uint8ClampedArray");
        jsi::Value arrVal = u8c_ctor.callAsConstructor(rt, static_cast<int>(data.size()));
        if (!data.empty() && arrVal.isObject()) {
            jsi::Value bufVal = arrVal.asObject(rt).getProperty(rt, "buffer");
            if (bufVal.isObject() && bufVal.asObject(rt).isArrayBuffer(rt)) {
                jsi::ArrayBuffer ab = bufVal.asObject(rt).getArrayBuffer(rt);
                if (ab.size(rt) >= data.size()) {
                    std::memcpy(ab.data(rt), data.data(), data.size());
                }
            }
        }
        return arrVal;
    });

    bind_fn(rt, native, "canvasPutImageData", 6, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 6) return jsi::Value::undefined();
        auto* c = self->get_canvas(to_i32(rt, args[0]));
        if (!c || !args[1].isObject()) return jsi::Value::undefined();
        jsi::Object ta = args[1].asObject(rt);
        jsi::Value bufVal = ta.getProperty(rt, "buffer");
        if (bufVal.isObject() && bufVal.asObject(rt).isArrayBuffer(rt)) {
            jsi::ArrayBuffer ab = bufVal.asObject(rt).getArrayBuffer(rt);
            size_t byte_off = static_cast<size_t>(to_num(rt, ta.getProperty(rt, "byteOffset"), 0.0));
            size_t byte_len = static_cast<size_t>(to_num(rt, ta.getProperty(rt, "byteLength"), static_cast<double>(ab.size(rt))));
            if (byte_off + byte_len <= ab.size(rt)) {
                c->put_image_data(ab.data(rt) + byte_off,
                                  to_i32(rt, args[2]), to_i32(rt, args[3]),
                                  to_i32(rt, args[4]), to_i32(rt, args[5]));
            }
        }
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "canvasAdjustTone", 4, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 4) return jsi::Value::undefined();
        if (auto* c = self->get_canvas(to_i32(rt, args[0]))) {
            c->adjust_tone(to_i32(rt, args[1]), to_i32(rt, args[2]), to_i32(rt, args[3]));
        }
        return jsi::Value::undefined();
    });
}

} // namespace mv_jsi
