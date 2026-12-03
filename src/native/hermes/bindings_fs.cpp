#include "hermes/bindings_internal.h"
#include "platform/platform.h"
#include "vita_config.h"

#include <jsi/instrumentation.h>

extern "C" {
struct SHUnit;
typedef SHUnit* (*MvAotCreator)(void);
MvAotCreator mv_find_aot_unit(const char* rel_path);
}

namespace mv_jsi {

void install_fs_bindings(jsi::Runtime& rt, jsi::Object& native, JsRuntime* self) {
	bind_fn(rt, native, "log", 1, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		std::string msg;
		for (size_t i = 0; i < count; ++i) {
			if (i > 0) msg += " ";
			msg += to_str(rt, args[i]);
		}
		platform::log_info("[JS] %s", msg.c_str());
		return jsi::Value::undefined();
	});

	bind_fn(rt, native, "error", 1, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		std::string msg;
		for (size_t i = 0; i < count; ++i) {
			if (i > 0) msg += " ";
			msg += to_str(rt, args[i]);
		}
		platform::log_error("[JS] %s", msg.c_str());
		return jsi::Value::undefined();
	});

	bind_fn(rt, native, "now", 0, [](jsi::Runtime&, const jsi::Value&, const jsi::Value*, size_t) -> jsi::Value {
		return jsi::Value(platform::now_ms());
	});

	// GC counters, to test whether collection pauses are behind the frame-time jitter that
	// survives the frame cap. Uses the same getHeapInfo map as memUsageMB above rather than
	// getRecordedGCStats(), which would need GCConfig::withShouldRecordStats at startup.
	bind_fn(rt, native, "gcInfo", 0, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value*, size_t) -> jsi::Value {
		auto info = rt.instrumentation().getHeapInfo(false);
		auto get = [&info](const char* key) -> double {
			auto it = info.find(key);
			return it != info.end() ? static_cast<double>(it->second) : 0.0;
		};
		jsi::Object out(rt);
		out.setProperty(rt, "collections", jsi::Value(get("hermes_numCollections")));
		out.setProperty(rt, "heapMB", jsi::Value(get("hermes_heapSize") / (1024.0 * 1024.0)));
		out.setProperty(rt, "allocMB", jsi::Value(get("hermes_allocatedBytes") / (1024.0 * 1024.0)));
		return jsi::Value(rt, out);
	});

	bind_fn(rt, native, "setFrameCap", 1, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		platform::set_frame_cap(count >= 1 ? to_num(rt, args[0], 0.0) : 0.0);
		return jsi::Value::undefined();
	});

	bind_fn(rt, native, "memUsageMB", 0, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value*, size_t) -> jsi::Value {
		auto info = rt.instrumentation().getHeapInfo(false);
		auto it = info.find("hermes_allocatedBytes");
		if (it != info.end()) {
			return jsi::Value(static_cast<double>(it->second) / (1024.0 * 1024.0));
		}
		return jsi::Value(0.0);
	});

	bind_fn(rt, native, "gc", 0, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value*, size_t) -> jsi::Value {
		rt.instrumentation().collectGarbage("manual");
		return jsi::Value::undefined();
	});

	bind_fn(rt, native, "memoryConfig", 0, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value*, size_t) -> jsi::Value {
		jsi::Object cfg(rt);
		cfg.setProperty(rt, "gcJsHeapMB", jsi::Value(mv_config::kGcJsHeapLimitMB));
		cfg.setProperty(rt, "gcCanvasMapMB", jsi::Value(mv_config::kGcCanvasMapLimitMB));
		cfg.setProperty(rt, "gcCanvasUiMB", jsi::Value(mv_config::kGcCanvasUiLimitMB));
		cfg.setProperty(rt, "imageCacheKeep", jsi::Value(mv_config::kImageCacheKeepOthers));
		cfg.setProperty(rt, "imageCacheTilesets", jsi::Value(mv_config::kImageCacheKeepTilesets));
		cfg.setProperty(rt, "imageCacheLimitPix", jsi::Value(mv_config::kImageCacheLimitPix));
		return jsi::Value(rt, cfg);
	});

	bind_fn(rt, native, "gameDir", 0, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value*, size_t) -> jsi::Value {
		return jsi::String::createFromUtf8(rt, platform::game_dir());
	});

	bind_fn(rt, native, "saveDir", 0, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value*, size_t) -> jsi::Value {
		return jsi::String::createFromUtf8(rt, platform::save_dir());
	});

	bind_fn(rt, native, "readText", 1, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 1) return jsi::Value::null();
		std::string path = platform::resolve_game_path(to_str(rt, args[0]));
		std::string text;
		if (!platform::read_file_text(path, text)) return jsi::Value::null();
		return jsi::String::createFromUtf8(rt, text);
	});

	bind_fn(rt, native, "writeText", 2, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 2) return jsi::Value(false);
		std::string path = platform::resolve_game_path(to_str(rt, args[0]));
		std::string text = to_str(rt, args[1]);
		return jsi::Value(platform::write_file_text(path, text));
	});

	bind_fn(rt, native, "writeOpen", 1, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 1) return jsi::Value(-1);
		std::string path = platform::resolve_game_path(to_str(rt, args[0]));
		return jsi::Value(platform::open_write_stream(path));
	});

	bind_fn(rt, native, "writeChunk", 2, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 2) return jsi::Value(false);
		int handle = static_cast<int>(to_num(rt, args[0], -1.0));
		std::string chunk = to_str(rt, args[1]);
		return jsi::Value(platform::write_stream_chunk(handle, chunk.data(), chunk.size()));
	});

	bind_fn(rt, native, "writeClose", 1, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 1) return jsi::Value(false);
		int handle = static_cast<int>(to_num(rt, args[0], -1.0));
		return jsi::Value(platform::close_write_stream(handle));
	});

	bind_fn(rt, native, "renameFile", 2, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 2) return jsi::Value(false);
		std::string from = platform::resolve_game_path(to_str(rt, args[0]));
		std::string to = platform::resolve_game_path(to_str(rt, args[1]));
		return jsi::Value(platform::rename_file(from, to));
	});

	bind_fn(rt, native, "fileExists", 1, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 1) return jsi::Value(false);
		std::string raw = to_str(rt, args[0]);
		if (mv_find_aot_unit(raw.c_str()) != nullptr) return jsi::Value(true);
		std::string path = platform::resolve_game_path(raw);
		return jsi::Value(platform::file_exists(path));
	});

	bind_fn(rt, native, "deleteFile", 1, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 1) return jsi::Value(false);
		std::string path = platform::resolve_game_path(to_str(rt, args[0]));
		return jsi::Value(platform::delete_file(path));
	});

	bind_fn(rt, native, "mkdir", 1, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 1) return jsi::Value::undefined();
		std::string path = platform::resolve_game_path(to_str(rt, args[0]));
		platform::ensure_dir(path);
		return jsi::Value::undefined();
	});

	bind_fn(rt, native, "evalScript", 1, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 1) return jsi::Value(false);
		return jsi::Value(self->eval_script_from_js(to_str(rt, args[0])));
	});
}

} // namespace mv_jsi
