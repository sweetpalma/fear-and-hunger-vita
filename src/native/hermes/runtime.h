#pragma once

#include "audio/audio.h"
#include "gfx/canvas2d.h"
#include "gfx/image_loader.h"
#include "gfx/renderer.h"
#include "mv/interpreter.h"
#include "mv/sprite_renderer.h"
#include "mv/tilemap_renderer.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace facebook {
namespace hermes {
class HermesRuntime;
}
}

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

	bool eval_script_from_js(const std::string& rel_path);

	Canvas2D* get_canvas(int id);
	int create_canvas(int w, int h);
	int adopt_canvas(std::unique_ptr<Canvas2D> canvas);
	void destroy_canvas(int id);
	bool is_shutting_down() const { return shutting_down_; }
	size_t canvas_count() const { return canvases_.size(); }
	size_t canvas_bytes() const;
	void canvas_memory_breakdown(size_t& mut_bytes, size_t& file_bytes, size_t& mut_count, size_t& file_count) const;
	size_t unload_file_backed_cpu_pixels();

	Renderer& renderer() { return renderer_; }
	AudioEngine& audio() { return audio_; }
	TilemapRenderer& tilemap() { return tilemap_; }
	SpriteRenderer& sprite_renderer() { return sprite_renderer_; }
	mv::GameInterpreter& interpreter() { return interpreter_; }
	ImageLoader& image_loader() { return image_loader_; }

private:
	void install_native_bindings();
	void flush_loaded_images();

	Renderer& renderer_;
	AudioEngine& audio_;
	TilemapRenderer tilemap_;
	SpriteRenderer sprite_renderer_;
	mv::GameInterpreter interpreter_;
	ImageLoader image_loader_;
	std::unique_ptr<facebook::hermes::HermesRuntime> rt_;

	int aot_units_loaded_ = 0;
	int eval_depth_ = 0;
	bool shutting_down_ = false;
	std::vector<std::string> pending_scripts_;

	int next_canvas_id_ = 1;
	std::unordered_map<int, std::unique_ptr<Canvas2D>> canvases_;
};
