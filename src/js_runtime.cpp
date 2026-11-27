#include "js_runtime.h"
#include "platform.h"

#include <cmath>
#include <cstring>

namespace {

JsRuntime* get_self(JSContext* ctx) {
    return static_cast<JsRuntime*>(JS_GetContextOpaque(ctx));
}

std::string js_to_str(JSContext* ctx, JSValueConst val) {
    const char* s = JS_ToCString(ctx, val);
    if (!s) return {};
    std::string out(s);
    JS_FreeCString(ctx, s);
    return out;
}

double js_to_num(JSContext* ctx, JSValueConst val, double def = 0.0) {
    double d = def;
    if (JS_ToFloat64(ctx, &d, val) < 0 || std::isnan(d)) return def;
    return d;
}

int32_t js_to_i32(JSContext* ctx, JSValueConst val, int32_t def = 0) {
    int32_t v = def;
    if (JS_ToInt32(ctx, &v, val) < 0) return def;
    return v;
}

// --- Logging ---
JSValue js_native_log(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    std::string msg;
    for (int i = 0; i < argc; ++i) {
        if (i > 0) msg += " ";
        msg += js_to_str(ctx, argv[i]);
    }
    platform::log_info("[JS] %s", msg.c_str());
    return JS_UNDEFINED;
}

JSValue js_native_error(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    std::string msg;
    for (int i = 0; i < argc; ++i) {
        if (i > 0) msg += " ";
        msg += js_to_str(ctx, argv[i]);
    }
    platform::log_error("[JS] %s", msg.c_str());
    return JS_UNDEFINED;
}

// --- Time & Paths ---
JSValue js_native_now(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    return JS_NewFloat64(ctx, platform::now_ms());
}

JSValue js_native_game_dir(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    return JS_NewString(ctx, platform::game_dir().c_str());
}

JSValue js_native_save_dir(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    return JS_NewString(ctx, platform::save_dir().c_str());
}

// --- Filesystem ---
JSValue js_native_read_text(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_NULL;
    std::string path = platform::resolve_game_path(js_to_str(ctx, argv[0]));
    std::string text;
    if (!platform::read_file_text(path, text)) return JS_NULL;
    return JS_NewStringLen(ctx, text.data(), text.size());
}

JSValue js_native_write_text(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 2) return JS_FALSE;
    std::string path = platform::resolve_game_path(js_to_str(ctx, argv[0]));
    std::string text = js_to_str(ctx, argv[1]);
    return JS_NewBool(ctx, platform::write_file_text(path, text));
}

JSValue js_native_file_exists(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_FALSE;
    std::string path = platform::resolve_game_path(js_to_str(ctx, argv[0]));
    return JS_NewBool(ctx, platform::file_exists(path));
}

JSValue js_native_delete_file(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_FALSE;
    std::string path = platform::resolve_game_path(js_to_str(ctx, argv[0]));
    return JS_NewBool(ctx, platform::delete_file(path));
}

JSValue js_native_mkdir(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_UNDEFINED;
    std::string path = platform::resolve_game_path(js_to_str(ctx, argv[0]));
    platform::ensure_dir(path);
    return JS_UNDEFINED;
}

JSValue js_native_eval_script(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_FALSE;
    std::string rel = js_to_str(ctx, argv[0]);
    std::string full = platform::resolve_game_path(rel);
    bool ok = get_self(ctx)->eval_file(full, rel);
    return JS_NewBool(ctx, ok);
}

// --- Canvas2D ---
JSValue js_canvas_create(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    int w = argc >= 1 ? js_to_i32(ctx, argv[0], 1) : 1;
    int h = argc >= 2 ? js_to_i32(ctx, argv[1], 1) : 1;
    return JS_NewInt32(ctx, get_self(ctx)->create_canvas(w, h));
}

JSValue js_canvas_destroy(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc >= 1) get_self(ctx)->destroy_canvas(js_to_i32(ctx, argv[0]));
    return JS_UNDEFINED;
}

JSValue js_canvas_resize(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 3) return JS_UNDEFINED;
    if (auto* c = get_self(ctx)->get_canvas(js_to_i32(ctx, argv[0]))) {
        c->resize(js_to_i32(ctx, argv[1]), js_to_i32(ctx, argv[2]));
    }
    return JS_UNDEFINED;
}

JSValue js_canvas_load_image(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_NULL;
    std::string full = platform::resolve_game_path(js_to_str(ctx, argv[0]));
    auto* self = get_self(ctx);
    int id = self->create_canvas(0, 0);
    auto* c = self->get_canvas(id);
    if (!c || !c->load_from_image_file(full)) {
        self->destroy_canvas(id);
        return JS_NULL;
    }
    JSValue res = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, res, "id", JS_NewInt32(ctx, id));
    JS_SetPropertyStr(ctx, res, "width", JS_NewInt32(ctx, c->width()));
    JS_SetPropertyStr(ctx, res, "height", JS_NewInt32(ctx, c->height()));
    return res;
}

JSValue js_canvas_save(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc >= 1) if (auto* c = get_self(ctx)->get_canvas(js_to_i32(ctx, argv[0]))) c->save();
    return JS_UNDEFINED;
}

JSValue js_canvas_restore(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc >= 1) if (auto* c = get_self(ctx)->get_canvas(js_to_i32(ctx, argv[0]))) c->restore();
    return JS_UNDEFINED;
}

JSValue js_canvas_set_state(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 3) return JS_UNDEFINED;
    auto* c = get_self(ctx)->get_canvas(js_to_i32(ctx, argv[0]));
    if (!c) return JS_UNDEFINED;
    std::string key = js_to_str(ctx, argv[1]);
    if (key == "fillStyle") c->set_fill_color(js_to_str(ctx, argv[2]));
    else if (key == "strokeStyle") c->set_stroke_color(js_to_str(ctx, argv[2]));
    else if (key == "globalAlpha") c->set_global_alpha(static_cast<float>(js_to_num(ctx, argv[2], 1.0)));
    else if (key == "lineWidth") c->set_line_width(static_cast<float>(js_to_num(ctx, argv[2], 1.0)));
    else if (key == "font") c->set_font(js_to_str(ctx, argv[2]));
    else if (key == "textAlign") c->set_text_align(js_to_str(ctx, argv[2]));
    else if (key == "textBaseline") c->set_text_baseline(js_to_str(ctx, argv[2]));
    else if (key == "globalCompositeOperation") c->set_composite(js_to_str(ctx, argv[2]));
    return JS_UNDEFINED;
}

JSValue js_canvas_set_gradient(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    // (id, isRadial, x0, y0, r0, x1, y1, r1, stopsArray)
    if (argc < 9) return JS_UNDEFINED;
    auto* c = get_self(ctx)->get_canvas(js_to_i32(ctx, argv[0]));
    if (!c) return JS_UNDEFINED;
    Gradient g;
    g.is_radial = JS_ToBool(ctx, argv[1]) != 0;
    g.x0 = static_cast<float>(js_to_num(ctx, argv[2]));
    g.y0 = static_cast<float>(js_to_num(ctx, argv[3]));
    g.r0 = static_cast<float>(js_to_num(ctx, argv[4]));
    g.x1 = static_cast<float>(js_to_num(ctx, argv[5]));
    g.y1 = static_cast<float>(js_to_num(ctx, argv[6]));
    g.r1 = static_cast<float>(js_to_num(ctx, argv[7]));

    JSValue len_v = JS_GetPropertyStr(ctx, argv[8], "length");
    int len = js_to_i32(ctx, len_v, 0);
    JS_FreeValue(ctx, len_v);
    for (int i = 0; i < len; ++i) {
        JSValue item = JS_GetPropertyUint32(ctx, argv[8], static_cast<uint32_t>(i));
        JSValue off_v = JS_GetPropertyUint32(ctx, item, 0);
        JSValue col_v = JS_GetPropertyUint32(ctx, item, 1);
        g.stops.push_back({static_cast<float>(js_to_num(ctx, off_v)), Canvas2D::parse_css_color(js_to_str(ctx, col_v))});
        JS_FreeValue(ctx, off_v);
        JS_FreeValue(ctx, col_v);
        JS_FreeValue(ctx, item);
    }
    c->set_fill_gradient(g);
    return JS_UNDEFINED;
}

JSValue js_canvas_clear_rect(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 5) return JS_UNDEFINED;
    if (auto* c = get_self(ctx)->get_canvas(js_to_i32(ctx, argv[0]))) {
        c->clear_rect(static_cast<float>(js_to_num(ctx, argv[1])),
                      static_cast<float>(js_to_num(ctx, argv[2])),
                      static_cast<float>(js_to_num(ctx, argv[3])),
                      static_cast<float>(js_to_num(ctx, argv[4])));
    }
    return JS_UNDEFINED;
}

JSValue js_canvas_fill_rect(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 5) return JS_UNDEFINED;
    if (auto* c = get_self(ctx)->get_canvas(js_to_i32(ctx, argv[0]))) {
        c->fill_rect(static_cast<float>(js_to_num(ctx, argv[1])),
                     static_cast<float>(js_to_num(ctx, argv[2])),
                     static_cast<float>(js_to_num(ctx, argv[3])),
                     static_cast<float>(js_to_num(ctx, argv[4])));
    }
    return JS_UNDEFINED;
}

JSValue js_canvas_stroke_rect(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 5) return JS_UNDEFINED;
    if (auto* c = get_self(ctx)->get_canvas(js_to_i32(ctx, argv[0]))) {
        c->stroke_rect(static_cast<float>(js_to_num(ctx, argv[1])),
                       static_cast<float>(js_to_num(ctx, argv[2])),
                       static_cast<float>(js_to_num(ctx, argv[3])),
                       static_cast<float>(js_to_num(ctx, argv[4])));
    }
    return JS_UNDEFINED;
}

JSValue js_canvas_fill_circle(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 4) return JS_UNDEFINED;
    if (auto* c = get_self(ctx)->get_canvas(js_to_i32(ctx, argv[0]))) {
        c->fill_circle(static_cast<float>(js_to_num(ctx, argv[1])),
                       static_cast<float>(js_to_num(ctx, argv[2])),
                       static_cast<float>(js_to_num(ctx, argv[3])));
    }
    return JS_UNDEFINED;
}

JSValue js_canvas_draw_image(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 10) return JS_UNDEFINED;
    auto* self = get_self(ctx);
    auto* dst = self->get_canvas(js_to_i32(ctx, argv[0]));
    auto* src = self->get_canvas(js_to_i32(ctx, argv[1]));
    if (dst && src) {
        dst->draw_image(*src,
                        static_cast<float>(js_to_num(ctx, argv[2])),
                        static_cast<float>(js_to_num(ctx, argv[3])),
                        static_cast<float>(js_to_num(ctx, argv[4])),
                        static_cast<float>(js_to_num(ctx, argv[5])),
                        static_cast<float>(js_to_num(ctx, argv[6])),
                        static_cast<float>(js_to_num(ctx, argv[7])),
                        static_cast<float>(js_to_num(ctx, argv[8])),
                        static_cast<float>(js_to_num(ctx, argv[9])));
    }
    return JS_UNDEFINED;
}

JSValue js_canvas_measure_text(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 2) return JS_NewFloat64(ctx, 0.0);
    auto* c = get_self(ctx)->get_canvas(js_to_i32(ctx, argv[0]));
    if (!c) return JS_NewFloat64(ctx, 0.0);
    return JS_NewFloat64(ctx, c->measure_text(js_to_str(ctx, argv[1])));
}

JSValue js_canvas_fill_text(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 4) return JS_UNDEFINED;
    if (auto* c = get_self(ctx)->get_canvas(js_to_i32(ctx, argv[0]))) {
        float mw = argc >= 5 ? static_cast<float>(js_to_num(ctx, argv[4], -1.0)) : -1.0f;
        c->fill_text(js_to_str(ctx, argv[1]),
                     static_cast<float>(js_to_num(ctx, argv[2])),
                     static_cast<float>(js_to_num(ctx, argv[3])),
                     mw);
    }
    return JS_UNDEFINED;
}

JSValue js_canvas_stroke_text(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 4) return JS_UNDEFINED;
    if (auto* c = get_self(ctx)->get_canvas(js_to_i32(ctx, argv[0]))) {
        float mw = argc >= 5 ? static_cast<float>(js_to_num(ctx, argv[4], -1.0)) : -1.0f;
        c->stroke_text(js_to_str(ctx, argv[1]),
                       static_cast<float>(js_to_num(ctx, argv[2])),
                       static_cast<float>(js_to_num(ctx, argv[3])),
                       mw);
    }
    return JS_UNDEFINED;
}

JSValue js_canvas_get_image_data(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 5) return JS_NULL;
    auto* c = get_self(ctx)->get_canvas(js_to_i32(ctx, argv[0]));
    if (!c) return JS_NULL;
    int x = js_to_i32(ctx, argv[1]);
    int y = js_to_i32(ctx, argv[2]);
    int w = js_to_i32(ctx, argv[3]);
    int h = js_to_i32(ctx, argv[4]);
    std::vector<uint8_t> data;
    c->get_image_data(x, y, w, h, data);
    JSValue ab = JS_NewArrayBufferCopy(ctx, data.data(), data.size());
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue u8c = JS_GetPropertyStr(ctx, global, "Uint8ClampedArray");
    JSValue arr = JS_CallConstructor(ctx, u8c, 1, &ab);
    JS_FreeValue(ctx, u8c);
    JS_FreeValue(ctx, global);
    JS_FreeValue(ctx, ab);
    return arr;
}

JSValue js_canvas_put_image_data(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 6) return JS_UNDEFINED;
    auto* c = get_self(ctx)->get_canvas(js_to_i32(ctx, argv[0]));
    if (!c) return JS_UNDEFINED;
    size_t byte_off = 0, byte_len = 0, bpe = 0;
    JSValue ab = JS_GetTypedArrayBuffer(ctx, argv[1], &byte_off, &byte_len, &bpe);
    if (!JS_IsException(ab)) {
        size_t ab_size = 0;
        uint8_t* ptr = JS_GetArrayBuffer(ctx, &ab_size, ab);
        if (ptr && byte_off + byte_len <= ab_size) {
            c->put_image_data(ptr + byte_off, js_to_i32(ctx, argv[2]), js_to_i32(ctx, argv[3]),
                              js_to_i32(ctx, argv[4]), js_to_i32(ctx, argv[5]));
        }
        JS_FreeValue(ctx, ab);
    }
    return JS_UNDEFINED;
}

// --- Renderer ---
JSValue js_render_begin(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    get_self(ctx)->renderer().begin_frame();
    return JS_UNDEFINED;
}

JSValue js_render_draw(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    // (canvasId, sx, sy, sw, sh, dx, dy, dw, dh, alpha, rot, pivX, pivY, tint, blend)
    if (argc < 15) return JS_UNDEFINED;
    auto* self = get_self(ctx);
    int cid = js_to_i32(ctx, argv[0]);
    auto* c = self->get_canvas(cid);
    if (!c) return JS_UNDEFINED;
    self->renderer().draw_canvas(
        cid, *c,
        static_cast<float>(js_to_num(ctx, argv[1])),
        static_cast<float>(js_to_num(ctx, argv[2])),
        static_cast<float>(js_to_num(ctx, argv[3])),
        static_cast<float>(js_to_num(ctx, argv[4])),
        static_cast<float>(js_to_num(ctx, argv[5])),
        static_cast<float>(js_to_num(ctx, argv[6])),
        static_cast<float>(js_to_num(ctx, argv[7])),
        static_cast<float>(js_to_num(ctx, argv[8])),
        static_cast<float>(js_to_num(ctx, argv[9], 1.0)),
        static_cast<float>(js_to_num(ctx, argv[10], 0.0)),
        static_cast<float>(js_to_num(ctx, argv[11], 0.0)),
        static_cast<float>(js_to_num(ctx, argv[12], 0.0)),
        static_cast<uint32_t>(js_to_i32(ctx, argv[13], 0xFFFFFF)),
        js_to_i32(ctx, argv[14], 0)
    );
    return JS_UNDEFINED;
}

JSValue js_render_rect(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 8) return JS_UNDEFINED;
    get_self(ctx)->renderer().draw_solid_rect(
        static_cast<float>(js_to_num(ctx, argv[0])),
        static_cast<float>(js_to_num(ctx, argv[1])),
        static_cast<float>(js_to_num(ctx, argv[2])),
        static_cast<float>(js_to_num(ctx, argv[3])),
        static_cast<uint8_t>(js_to_i32(ctx, argv[4])),
        static_cast<uint8_t>(js_to_i32(ctx, argv[5])),
        static_cast<uint8_t>(js_to_i32(ctx, argv[6])),
        static_cast<uint8_t>(js_to_i32(ctx, argv[7]))
    );
    return JS_UNDEFINED;
}

JSValue js_render_end(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    get_self(ctx)->renderer().end_frame();
    return JS_UNDEFINED;
}

// --- Audio ---
JSValue js_audio_load(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_NewInt32(ctx, 0);
    std::string full = platform::resolve_game_path(js_to_str(ctx, argv[0]));
    return JS_NewInt32(ctx, get_self(ctx)->audio().load(full));
}

JSValue js_audio_play(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 6) return JS_UNDEFINED;
    get_self(ctx)->audio().play(
        js_to_i32(ctx, argv[0]),
        JS_ToBool(ctx, argv[1]) != 0,
        static_cast<float>(js_to_num(ctx, argv[2], 1.0)),
        static_cast<float>(js_to_num(ctx, argv[3], 1.0)),
        static_cast<float>(js_to_num(ctx, argv[4], 0.0)),
        static_cast<float>(js_to_num(ctx, argv[5], 0.0))
    );
    return JS_UNDEFINED;
}

JSValue js_audio_stop(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc >= 1) get_self(ctx)->audio().stop(js_to_i32(ctx, argv[0]));
    return JS_UNDEFINED;
}

JSValue js_audio_update(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 4) return JS_UNDEFINED;
    get_self(ctx)->audio().update(
        js_to_i32(ctx, argv[0]),
        static_cast<float>(js_to_num(ctx, argv[1], 1.0)),
        static_cast<float>(js_to_num(ctx, argv[2], 1.0)),
        static_cast<float>(js_to_num(ctx, argv[3], 0.0))
    );
    return JS_UNDEFINED;
}

JSValue js_audio_pos(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_NewFloat64(ctx, 0.0);
    return JS_NewFloat64(ctx, get_self(ctx)->audio().get_position(js_to_i32(ctx, argv[0])));
}

} // namespace

JsRuntime::JsRuntime(Renderer& renderer, AudioEngine& audio)
    : renderer_(renderer), audio_(audio) {}

JsRuntime::~JsRuntime() {
    shutdown();
}

bool JsRuntime::init() {
    rt_ = JS_NewRuntime();
    if (!rt_) return false;
#ifdef PLATFORM_VITA
    JS_SetMemoryLimit(rt_, 128 * 1024 * 1024); // 128 MB JS heap cap inside 180 MB newlib heap
#else
    JS_SetMemoryLimit(rt_, 512 * 1024 * 1024);
#endif
    JS_SetMaxStackSize(rt_, 1536 * 1024); // 1.5 MB JS stack (safe inside 4 MB Vita main thread stack)

    ctx_ = JS_NewContext(rt_);
    if (!ctx_) return false;
    JS_SetContextOpaque(ctx_, this);

    install_native_bindings();
    return true;
}

void JsRuntime::shutdown() {
    canvases_.clear();
    if (ctx_) {
        JS_FreeContext(ctx_);
        ctx_ = nullptr;
    }
    if (rt_) {
        JS_FreeRuntime(rt_);
        rt_ = nullptr;
    }
}

void JsRuntime::install_native_bindings() {
    JSValue global = JS_GetGlobalObject(ctx_);
    JSValue native = JS_NewObject(ctx_);

    auto bind = [&](const char* name, JSCFunction* fn, int nargs) {
        JS_SetPropertyStr(ctx_, native, name, JS_NewCFunction(ctx_, fn, name, nargs));
    };

    bind("log", js_native_log, 1);
    bind("error", js_native_error, 1);
    bind("now", js_native_now, 0);
    bind("gameDir", js_native_game_dir, 0);
    bind("saveDir", js_native_save_dir, 0);
    bind("readText", js_native_read_text, 1);
    bind("writeText", js_native_write_text, 2);
    bind("fileExists", js_native_file_exists, 1);
    bind("deleteFile", js_native_delete_file, 1);
    bind("mkdir", js_native_mkdir, 1);
    bind("evalScript", js_native_eval_script, 1);

    bind("canvasCreate", js_canvas_create, 2);
    bind("canvasDestroy", js_canvas_destroy, 1);
    bind("canvasResize", js_canvas_resize, 3);
    bind("canvasLoadImage", js_canvas_load_image, 1);
    bind("canvasSave", js_canvas_save, 1);
    bind("canvasRestore", js_canvas_restore, 1);
    bind("canvasSetState", js_canvas_set_state, 3);
    bind("canvasSetGradient", js_canvas_set_gradient, 9);
    bind("canvasClearRect", js_canvas_clear_rect, 5);
    bind("canvasFillRect", js_canvas_fill_rect, 5);
    bind("canvasStrokeRect", js_canvas_stroke_rect, 5);
    bind("canvasFillCircle", js_canvas_fill_circle, 4);
    bind("canvasDrawImage", js_canvas_draw_image, 10);
    bind("canvasMeasureText", js_canvas_measure_text, 2);
    bind("canvasFillText", js_canvas_fill_text, 5);
    bind("canvasStrokeText", js_canvas_stroke_text, 5);
    bind("canvasGetImageData", js_canvas_get_image_data, 5);
    bind("canvasPutImageData", js_canvas_put_image_data, 6);

    bind("renderBegin", js_render_begin, 0);
    bind("renderDraw", js_render_draw, 15);
    bind("renderRect", js_render_rect, 8);
    bind("renderEnd", js_render_end, 0);

    bind("audioLoad", js_audio_load, 1);
    bind("audioPlay", js_audio_play, 6);
    bind("audioStop", js_audio_stop, 1);
    bind("audioUpdate", js_audio_update, 4);
    bind("audioPos", js_audio_pos, 1);

    JS_SetPropertyStr(ctx_, global, "__native", native);
    JS_FreeValue(ctx_, global);
}

void JsRuntime::dump_exception() {
    JSValue ex = JS_GetException(ctx_);
    std::string msg = js_to_str(ctx_, ex);
    platform::log_error("Uncaught JS exception: %s", msg.c_str());
    JSValue stack = JS_GetPropertyStr(ctx_, ex, "stack");
    if (!JS_IsUndefined(stack)) {
        std::string st = js_to_str(ctx_, stack);
        platform::log_error("%s", st.c_str());
    }
    JS_FreeValue(ctx_, stack);
    JS_FreeValue(ctx_, ex);
}

bool JsRuntime::eval_string(const std::string& code, const std::string& filename) {
    JSValue val = JS_Eval(ctx_, code.c_str(), code.size(), filename.c_str(), JS_EVAL_TYPE_GLOBAL);
    bool ok = !JS_IsException(val);
    if (!ok) dump_exception();
    JS_FreeValue(ctx_, val);

    // Drain pending microtasks/promises
    JSContext* pctx = nullptr;
    while (JS_ExecutePendingJob(rt_, &pctx) > 0) {}
    return ok;
}

bool JsRuntime::eval_file(const std::string& full_path, const std::string& display_name) {
    std::string code;
    if (!platform::read_file_text(full_path, code)) {
        platform::log_error("Failed to read JS file: %s", full_path.c_str());
        return false;
    }
    return eval_string(code, display_name.empty() ? full_path : display_name);
}

void JsRuntime::trigger_onload() {
    eval_string("if (typeof window.__triggerOnload === 'function') window.__triggerOnload();", "<onload>");
}

void JsRuntime::tick_frame(double now_ms) {
    JSValue global = JS_GetGlobalObject(ctx_);
    JSValue fn = JS_GetPropertyStr(ctx_, global, "__tickFrame");
    if (JS_IsFunction(ctx_, fn)) {
        JSValue arg = JS_NewFloat64(ctx_, now_ms);
        JSValue res = JS_Call(ctx_, fn, global, 1, &arg);
        if (JS_IsException(res)) dump_exception();
        JS_FreeValue(ctx_, res);
        JS_FreeValue(ctx_, arg);
    }
    JS_FreeValue(ctx_, fn);
    JS_FreeValue(ctx_, global);

    JSContext* pctx = nullptr;
    while (JS_ExecutePendingJob(rt_, &pctx) > 0) {}
}

void JsRuntime::dispatch_key(bool is_down, int key_code) {
    JSValue global = JS_GetGlobalObject(ctx_);
    JSValue fn = JS_GetPropertyStr(ctx_, global, "__dispatchKey");
    if (JS_IsFunction(ctx_, fn)) {
        JSValue args[2] = {JS_NewBool(ctx_, is_down), JS_NewInt32(ctx_, key_code)};
        JSValue res = JS_Call(ctx_, fn, global, 2, args);
        if (JS_IsException(res)) dump_exception();
        JS_FreeValue(ctx_, res);
        JS_FreeValue(ctx_, args[0]);
        JS_FreeValue(ctx_, args[1]);
    }
    JS_FreeValue(ctx_, fn);
    JS_FreeValue(ctx_, global);
}

void JsRuntime::dispatch_pointer(const std::string& type, int x, int y) {
    JSValue global = JS_GetGlobalObject(ctx_);
    JSValue fn = JS_GetPropertyStr(ctx_, global, "__dispatchPointer");
    if (JS_IsFunction(ctx_, fn)) {
        JSValue args[3] = {JS_NewString(ctx_, type.c_str()), JS_NewInt32(ctx_, x), JS_NewInt32(ctx_, y)};
        JSValue res = JS_Call(ctx_, fn, global, 3, args);
        if (JS_IsException(res)) dump_exception();
        JS_FreeValue(ctx_, res);
        JS_FreeValue(ctx_, args[0]);
        JS_FreeValue(ctx_, args[1]);
        JS_FreeValue(ctx_, args[2]);
    }
    JS_FreeValue(ctx_, fn);
    JS_FreeValue(ctx_, global);
}

int JsRuntime::create_canvas(int w, int h) {
    int id = next_canvas_id_++;
    canvases_[id] = std::make_unique<Canvas2D>(w, h);
    return id;
}

Canvas2D* JsRuntime::get_canvas(int id) {
    auto it = canvases_.find(id);
    return it != canvases_.end() ? it->second.get() : nullptr;
}

void JsRuntime::destroy_canvas(int id) {
    renderer_.release_texture(id);
    canvases_.erase(id);
}
