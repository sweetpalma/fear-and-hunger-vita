#include "hermes/bindings_internal.h"

namespace fh_jsi {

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
}

} // namespace fh_jsi
