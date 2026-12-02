#include "hermes/bindings_internal.h"

namespace mv_jsi {

void install_render_bindings(jsi::Runtime& rt, jsi::Object& native, JsRuntime* self) {
    bind_fn(rt, native, "renderBegin", 0, [self](jsi::Runtime&, const jsi::Value&, const jsi::Value*, size_t) -> jsi::Value {
        self->renderer().begin_frame();
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "renderDraw", 15, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 15) return jsi::Value::undefined();
        int cid = to_i32(rt, args[0]);
        auto* c = self->get_canvas(cid);
        if (!c) return jsi::Value::undefined();
        self->renderer().draw_canvas(
            cid, *c,
            static_cast<float>(to_num(rt, args[1])),
            static_cast<float>(to_num(rt, args[2])),
            static_cast<float>(to_num(rt, args[3])),
            static_cast<float>(to_num(rt, args[4])),
            static_cast<float>(to_num(rt, args[5])),
            static_cast<float>(to_num(rt, args[6])),
            static_cast<float>(to_num(rt, args[7])),
            static_cast<float>(to_num(rt, args[8])),
            static_cast<float>(to_num(rt, args[9], 1.0)),
            static_cast<float>(to_num(rt, args[10], 0.0)),
            static_cast<float>(to_num(rt, args[11], 0.0)),
            static_cast<float>(to_num(rt, args[12], 0.0)),
            static_cast<uint32_t>(to_i32(rt, args[13], 0xFFFFFF)),
            to_i32(rt, args[14], 0));
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "renderRect", 8, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 8) return jsi::Value::undefined();
        self->renderer().draw_solid_rect(
            static_cast<float>(to_num(rt, args[0])),
            static_cast<float>(to_num(rt, args[1])),
            static_cast<float>(to_num(rt, args[2])),
            static_cast<float>(to_num(rt, args[3])),
            static_cast<uint8_t>(to_i32(rt, args[4])),
            static_cast<uint8_t>(to_i32(rt, args[5])),
            static_cast<uint8_t>(to_i32(rt, args[6])),
            static_cast<uint8_t>(to_i32(rt, args[7])));
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "renderEnd", 0, [self](jsi::Runtime&, const jsi::Value&, const jsi::Value*, size_t) -> jsi::Value {
        self->renderer().end_frame();
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "tilemapSetData", 3, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 3 || !args[2].isObject()) return jsi::Value::undefined();
        int w = to_i32(rt, args[0]);
        int h = to_i32(rt, args[1]);
        jsi::Object arrObj = args[2].asObject(rt);
        if (!arrObj.isArray(rt)) return jsi::Value::undefined();
        jsi::Array arr = arrObj.asArray(rt);
        size_t len = arr.size(rt);
        std::vector<int32_t> data(len);
        for (size_t i = 0; i < len; ++i) {
            data[i] = to_i32(rt, arr.getValueAtIndex(rt, i));
        }
        self->tilemap().set_data(w, h, std::move(data));
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "tilemapSetFlags", 1, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 1 || !args[0].isObject()) return jsi::Value::undefined();
        jsi::Object arrObj = args[0].asObject(rt);
        if (!arrObj.isArray(rt)) return jsi::Value::undefined();
        jsi::Array arr = arrObj.asArray(rt);
        size_t len = arr.size(rt);
        std::vector<int32_t> flags(len);
        for (size_t i = 0; i < len; ++i) {
            flags[i] = to_i32(rt, arr.getValueAtIndex(rt, i));
        }
        self->tilemap().set_flags(std::move(flags));
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "renderTilemap", 10, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 10 || !args[9].isObject()) return jsi::Value::undefined();
        int layer = to_i32(rt, args[0]);
        float ox = static_cast<float>(to_num(rt, args[1]));
        float oy = static_cast<float>(to_num(rt, args[2]));
        int anim = to_i32(rt, args[3]);
        bool hwrap = to_bool(rt, args[4]);
        bool vwrap = to_bool(rt, args[5]);
        float off_x = static_cast<float>(to_num(rt, args[6]));
        float off_y = static_cast<float>(to_num(rt, args[7]));
        float alpha = static_cast<float>(to_num(rt, args[8], 1.0));
        int bids[9] = {0};
        jsi::Object arrObj = args[9].asObject(rt);
        if (arrObj.isArray(rt)) {
            jsi::Array arr = arrObj.asArray(rt);
            size_t len = arr.size(rt);
            for (size_t i = 0; i < len && i < 9; ++i) {
                bids[i] = to_i32(rt, arr.getValueAtIndex(rt, i));
            }
        }
        self->tilemap().render_layer(*self, self->renderer(),
                                     layer, ox, oy, anim, hwrap, vwrap,
                                     off_x, off_y, alpha, bids);
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "renderLightmap", 4, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 4 || !args[3].isObject()) return jsi::Value::undefined();
        uint8_t ar = static_cast<uint8_t>(std::max(0, std::min(255, to_i32(rt, args[0]))));
        uint8_t ag = static_cast<uint8_t>(std::max(0, std::min(255, to_i32(rt, args[1]))));
        uint8_t ab = static_cast<uint8_t>(std::max(0, std::min(255, to_i32(rt, args[2]))));

        static std::vector<Renderer::Light> lights;
        lights.clear();
        jsi::Object arrObj = args[3].asObject(rt);
        if (arrObj.isArray(rt)) {
            jsi::Array arr = arrObj.asArray(rt);
            size_t len = arr.size(rt);
            size_t n = len / 6;
            lights.reserve(n);
            for (size_t i = 0; i + 5 < len; i += 6) {
                Renderer::Light l{};
                l.x = static_cast<float>(to_num(rt, arr.getValueAtIndex(rt, i + 0)));
                l.y = static_cast<float>(to_num(rt, arr.getValueAtIndex(rt, i + 1)));
                l.radius = static_cast<float>(to_num(rt, arr.getValueAtIndex(rt, i + 2)));
                l.r = static_cast<uint8_t>(std::max(0, std::min(255, to_i32(rt, arr.getValueAtIndex(rt, i + 3), 255))));
                l.g = static_cast<uint8_t>(std::max(0, std::min(255, to_i32(rt, arr.getValueAtIndex(rt, i + 4), 255))));
                l.b = static_cast<uint8_t>(std::max(0, std::min(255, to_i32(rt, arr.getValueAtIndex(rt, i + 5), 255))));
                lights.push_back(l);
            }
        }
        self->renderer().draw_lightmap(ar, ag, ab, lights.data(), lights.size());
        return jsi::Value::undefined();
    });
}

} // namespace mv_jsi
