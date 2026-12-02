#pragma once

#include "hermes/runtime.h"

#include <jsi/jsi.h>

#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>

namespace mv_jsi {

namespace jsi = facebook::jsi;

inline std::string to_str(jsi::Runtime& rt, const jsi::Value& val) {
    if (val.isString()) return val.asString(rt).utf8(rt);
    if (val.isUndefined()) return "undefined";
    if (val.isNull()) return "null";
    return val.toString(rt).utf8(rt);
}

inline double to_num(jsi::Runtime& rt, const jsi::Value& val, double def = 0.0) {
    if (val.isNumber()) {
        double d = val.getNumber();
        return std::isnan(d) ? def : d;
    }
    if (val.isBool()) return val.getBool() ? 1.0 : 0.0;
    if (val.isNull()) return 0.0;
    if (val.isUndefined()) return def;
    if (val.isString()) {
        std::string s = val.asString(rt).utf8(rt);
        if (s.empty()) return 0.0;
        char* end = nullptr;
        double d = std::strtod(s.c_str(), &end);
        if (end == s.c_str() || std::isnan(d)) return def;
        return d;
    }
    return def;
}

inline int32_t to_i32(jsi::Runtime& rt, const jsi::Value& val, int32_t def = 0) {
    if (val.isUndefined()) return def;
    double d = to_num(rt, val, static_cast<double>(def));
    if (!std::isfinite(d)) return 0;
    return static_cast<int32_t>(static_cast<int64_t>(d));
}

inline bool to_bool(jsi::Runtime& rt, const jsi::Value& val) {
    if (val.isBool()) return val.getBool();
    if (val.isNumber()) {
        double d = val.getNumber();
        return d != 0.0 && !std::isnan(d);
    }
    if (val.isNull() || val.isUndefined()) return false;
    if (val.isString()) return !val.asString(rt).utf8(rt).empty();
    return true;
}

inline void bind_fn(jsi::Runtime& rt,
                    jsi::Object& target,
                    const char* name,
                    unsigned int param_count,
                    jsi::HostFunctionType fn) {
    target.setProperty(
        rt,
        name,
        jsi::Function::createFromHostFunction(
            rt,
            jsi::PropNameID::forAscii(rt, name),
            param_count,
            std::move(fn)));
}

void install_fs_bindings(jsi::Runtime& rt, jsi::Object& native, JsRuntime* self);
void install_canvas_bindings(jsi::Runtime& rt, jsi::Object& native, JsRuntime* self);
void install_render_bindings(jsi::Runtime& rt, jsi::Object& native, JsRuntime* self);
void install_audio_bindings(jsi::Runtime& rt, jsi::Object& native, JsRuntime* self);

} // namespace mv_jsi
