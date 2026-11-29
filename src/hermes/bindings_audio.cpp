#include "hermes/bindings_internal.h"
#include "platform.h"

namespace fh_jsi {

void install_audio_bindings(jsi::Runtime& rt, jsi::Object& native, JsRuntime* self) {
    bind_fn(rt, native, "audioLoad", 1, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 1) return jsi::Value(0);
        std::string full = platform::resolve_game_path(to_str(rt, args[0]));
        return jsi::Value(self->audio().load(full));
    });

    bind_fn(rt, native, "audioPlay", 6, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 6) return jsi::Value::undefined();
        self->audio().play(
            to_i32(rt, args[0]),
            to_bool(rt, args[1]),
            static_cast<float>(to_num(rt, args[2], 1.0)),
            static_cast<float>(to_num(rt, args[3], 1.0)),
            static_cast<float>(to_num(rt, args[4], 0.0)),
            static_cast<float>(to_num(rt, args[5], 0.0)));
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "audioStop", 1, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count >= 1) self->audio().stop(to_i32(rt, args[0]));
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "audioUpdate", 4, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 4) return jsi::Value::undefined();
        self->audio().update(
            to_i32(rt, args[0]),
            static_cast<float>(to_num(rt, args[1], 1.0)),
            static_cast<float>(to_num(rt, args[2], 1.0)),
            static_cast<float>(to_num(rt, args[3], 0.0)));
        return jsi::Value::undefined();
    });

    bind_fn(rt, native, "audioPos", 1, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 1) return jsi::Value(0.0);
        return jsi::Value(self->audio().get_position(to_i32(rt, args[0])));
    });

    bind_fn(rt, native, "audioIsPlaying", 1, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
        if (count < 1) return jsi::Value(false);
        return jsi::Value(self->audio().is_playing(to_i32(rt, args[0])));
    });
}

} // namespace fh_jsi
