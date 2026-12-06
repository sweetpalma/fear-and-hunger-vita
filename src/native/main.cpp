#include "audio/audio.h"
#include "gfx/canvas2d.h"
#include "gfx/error_screen.h"
#include "gfx/pixel_pool.h"
#include "hermes/runtime.h"
#include "platform/platform.h"
#include "gfx/renderer.h"
#include "vita_config.h"

#include <SDL.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#ifdef PLATFORM_VITA
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <cstdint>
#include <malloc.h>
#include <mutex>
// Vita default main thread stack is only 256 KB; sizes come from src/vita_config.h.
int _newlib_heap_size_user = static_cast<int>(mv_config::kVitaNewlibHeapBytes);
unsigned int sceUserMainThreadStackSize = static_cast<unsigned int>(mv_config::kVitaMainThreadStackBytes);

// Suppress vitaGL's built-in boot splashscreen (precompiled into vitasdk's libvitaGL.a)
extern "C" void __wrap_invoke_splashscreen(void) {}

// Dedicated OS memblock pool for 4 MB-aligned Hermes HadesGC segments via --wrap=memalign/--wrap=free.
// Completely isolated from newlib dlmalloc so Canvas2D allocations can NEVER fragment Hermes GC segments!
namespace {
constexpr size_t kHermesSegSize = mv_config::kHermesSegBytes;
constexpr size_t kHermesMaxSegs = mv_config::kHermesMaxSegs;

std::mutex g_hermes_pool_mu;
uintptr_t g_hermes_pool_base = 0;
size_t g_hermes_num_segs = 0;
bool g_hermes_slot_used[kHermesMaxSegs] = {};

void ensure_hermes_pool() {
	if (g_hermes_pool_base != 0) return;
	const size_t try_segs[] = { 16, 14, 12, 10, 8 };
	for (size_t n : try_segs) {
		size_t pool_bytes = (n + 1) * kHermesSegSize;
		SceUID uid = sceKernelAllocMemBlock("HermesHeap", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, pool_bytes, nullptr);
		if (uid < 0) continue;
		void* raw = nullptr;
		if (sceKernelGetMemBlockBase(uid, &raw) < 0 || !raw) {
			sceKernelFreeMemBlock(uid);
			continue;
		}
		uintptr_t addr = reinterpret_cast<uintptr_t>(raw);
		g_hermes_pool_base = (addr + kHermesSegSize - 1) & ~(kHermesSegSize - 1);
		g_hermes_num_segs = n;
		break;
	}
}
} // namespace

extern "C" {
void* __real_memalign(size_t alignment, size_t size);
void __real_free(void* ptr);

void* __wrap_memalign(size_t alignment, size_t size) {
	if (size == kHermesSegSize && alignment <= kHermesSegSize) {
		std::lock_guard<std::mutex> lock(g_hermes_pool_mu);
		ensure_hermes_pool();
		if (g_hermes_pool_base) {
			for (size_t i = 0; i < g_hermes_num_segs; ++i) {
				if (!g_hermes_slot_used[i]) {
					g_hermes_slot_used[i] = true;
					return reinterpret_cast<void*>(g_hermes_pool_base + i * kHermesSegSize);
				}
			}
		}
	}
	return __real_memalign(alignment, size);
}

void __wrap_free(void* ptr) {
	uintptr_t base = g_hermes_pool_base;
	if (base && ptr) {
		uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
		if (addr >= base && addr < base + g_hermes_num_segs * kHermesSegSize) {
			std::lock_guard<std::mutex> lock(g_hermes_pool_mu);
			g_hermes_slot_used[(addr - base) / kHermesSegSize] = false;
			return;
		}
	}
	__real_free(ptr);
}
}
#endif

namespace {

int sdl_key_to_dom_keycode(SDL_Keycode sym) {
	switch (sym) {
		case SDLK_RETURN: case SDLK_KP_ENTER: return 13;
		case SDLK_SPACE: return 32;
		case SDLK_ESCAPE: return 27;
		case SDLK_LSHIFT: case SDLK_RSHIFT: return 16;
		case SDLK_LCTRL: case SDLK_RCTRL: return 17;
		case SDLK_LALT: case SDLK_RALT: return 18;
		case SDLK_LEFT: return 37;
		case SDLK_UP: return 38;
		case SDLK_RIGHT: return 39;
		case SDLK_DOWN: return 40;
		case SDLK_PAGEUP: return 33;
		case SDLK_PAGEDOWN: return 34;
		case SDLK_z: return 90;
		case SDLK_x: return 88;
		case SDLK_w: return 87;
		case SDLK_a: return 65;
		case SDLK_s: return 83;
		case SDLK_d: return 68;
		case SDLK_q: return 81;
		case SDLK_e: return 69;
		case SDLK_F5: return 116; // Debug quick-save screen
		default: return 0;
	}
}

// PS Vita / GameController -> RPG Maker MV keycodes
int controller_btn_to_dom_keycode(uint8_t btn) {
	switch (btn) {
		case SDL_CONTROLLER_BUTTON_A: return 90;            // Cross -> Z (OK)
		case SDL_CONTROLLER_BUTTON_B: return 88;            // Circle -> X (Cancel)
		case SDL_CONTROLLER_BUTTON_X: return 16;            // Square -> Shift (Dash)
		case SDL_CONTROLLER_BUTTON_Y: return 27;            // Triangle -> Esc (Menu)
		case SDL_CONTROLLER_BUTTON_START: return 27;        // Start -> Menu
		case SDL_CONTROLLER_BUTTON_BACK: return 116;        // Select -> Debug Save screen
		case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return 33; // L -> PageUp
		case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return 34;// R -> PageDown
		case SDL_CONTROLLER_BUTTON_DPAD_UP: return 38;
		case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return 40;
		case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return 37;
		case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return 39;
		default: return 0;
	}
}

// --- Frame-period histogram -------------------------------------------------
//
// Judder is made of variance, not of average throughput, and an average cannot
// see variance: a 60-frame window reported as "28 FPS" is either 60 uniform
// 35.7 ms frames (which looks fine) or 48 frames at 33 ms mixed with 12 at
// 50 ms (which looks terrible). Those need opposite fixes.
//
// Periods are bucketed by how many 16.67 ms display vblanks they span. PRESENTVSYNC
// is not effective on the Vita path, so nothing forces a period onto that grid --
// which is exactly why the grid is worth measuring against. A healthy capped scene
// puts nearly every sample in one bucket; spread into the neighbouring buckets is
// the overrun, and a count in a bucket *below* the target means frames are being
// released early.
class FrameStats {
public:
	static constexpr int kWindow = 60;

	void add(double period_ms) {
		if (count_ < kWindow) samples_[count_] = period_ms;
		++count_;
		int vbl = static_cast<int>(period_ms / kVblankMs + 0.5);
		if (vbl < 1) vbl = 1;
		if (vbl > kBuckets) vbl = kBuckets;
		++buckets_[vbl - 1];
	}

	bool window_full() const { return count_ >= kWindow; }

	// "vbl 1:0 2:48 3:12 4:0 5+:0 ms p50=33.4 p95=50.1 max=51.2"
	std::string summary() const {
		int n = count_ < kWindow ? count_ : kWindow;
		if (n <= 0) return "no frames";

		double sorted[kWindow];
		std::copy(samples_, samples_ + n, sorted);
		std::sort(sorted, sorted + n);

		std::string out = "vbl";
		char buf[64];
		for (int i = 0; i < kBuckets; ++i) {
			std::snprintf(buf, sizeof(buf), " %d%s:%d", i + 1,
						  (i == kBuckets - 1) ? "+" : "", buckets_[i]);
			out += buf;
		}
		std::snprintf(buf, sizeof(buf), " ms p50=%.1f p95=%.1f max=%.1f",
					  sorted[pct_index(n, 0.50)], sorted[pct_index(n, 0.95)], sorted[n - 1]);
		out += buf;
		return out;
	}

	void reset() {
		count_ = 0;
		for (int i = 0; i < kBuckets; ++i) buckets_[i] = 0;
	}

private:
	static constexpr double kVblankMs = 1000.0 / 60.0;
	static constexpr int kBuckets = 5; // 1, 2, 3, 4, 5-or-more vblanks

	static int pct_index(int n, double p) {
		int idx = static_cast<int>(p * static_cast<double>(n - 1) + 0.5);
		if (idx < 0) idx = 0;
		if (idx >= n) idx = n - 1;
		return idx;
	}

	double samples_[kWindow] = {};
	int buckets_[kBuckets] = {};
	int count_ = 0;
};

} // namespace

int main(int argc, char** argv) {
	std::string game_dir_override;
	std::string pak_override;
	std::string dump_frame_path;
	bool headless = false;
	int max_frames = 0;

	for (int i = 1; i < argc; ++i) {
		std::string arg = argv[i];
		if (arg == "--headless") {
			headless = true;
		} else if (arg == "--game-dir" && i + 1 < argc) {
			game_dir_override = argv[++i];
		} else if (arg == "--pak" && i + 1 < argc) {
			pak_override = argv[++i];
		} else if (arg == "--frames" && i + 1 < argc) {
			max_frames = std::atoi(argv[++i]);
		} else if (arg == "--dump-frame" && i + 1 < argc) {
			dump_frame_path = argv[++i];
		}
	}

	double t_boot0 = platform::now_ms();
	platform::init(game_dir_override, pak_override);
	double t_plat = platform::now_ms();
#ifdef PLATFORM_VITA
	// Reserve isolated OS memblock pools BEFORE vitaGL / SDL2 allocates user RAM memblocks
	ensure_hermes_pool();
	platform::log_info("HermesHeap pool: %u MB at 0x%08x",
					   static_cast<unsigned>((g_hermes_num_segs * kHermesSegSize) / (1024 * 1024)),
					   static_cast<unsigned>(g_hermes_pool_base));
	pixel_pool::init();
#endif
	double t_pool = platform::now_ms();
	platform::log_info("Fear & Hunger Static Hermes AOT Runtime starting (game_dir=%s)", platform::game_dir().c_str());
	platform::log_info("[BootProf] platform::init=%.1fms hermes_pool=%.1fms (t=%.1fms)",
					   t_plat - t_boot0, t_pool - t_plat, t_pool);

	if (!headless) {
		if (SDL_Init(0) < 0) {
			platform::log_error("SDL_Init(0) failed: %s", SDL_GetError());
#ifdef PLATFORM_VITA
			sceKernelExitProcess(1);
#endif
			return 1;
		}
	}
	double t_sdl = platform::now_ms();

	// Load game font (Eczar-Regular.ttf or fallback mplus-1m-regular.ttf)
	std::string font_path = platform::resolve_game_path("fonts/Eczar-Regular.ttf");
	if (!platform::file_exists(font_path)) {
		font_path = platform::resolve_game_path("fonts/mplus-1m-regular.ttf");
	}
	Canvas2D::load_default_font(font_path);
	double t_font = platform::now_ms();

	Renderer renderer;
	if (!renderer.init(816, 624, headless)) {
		return 1;
	}

	// Without usable game data every subsequent eval_file() fails and the
	// process used to exit straight into a black screen with nothing but
	// debug.log to explain it. Say so on screen instead. This has to come after
	// renderer.init() to have somewhere to draw, but before the first
	// eval_file(). Damaged data gets its own message: "copy game.pak over" is
	// the wrong advice when the file is already there and broken.
	const platform::GameDataStatus data_status = platform::game_data_status();
	if (data_status != platform::GameDataStatus::Ok) {
		const bool corrupt = (data_status == platform::GameDataStatus::Corrupt);
		platform::log_error("Cannot boot: game data %s (game_dir=%s)%s%s",
							corrupt ? "is damaged" : "not found",
							platform::game_dir().c_str(),
							platform::game_data_detail().empty() ? "" : " -- ",
							platform::game_data_detail().c_str());

		std::vector<std::string> msg;
		if (corrupt) {
			msg.push_back("GAME DATA IS DAMAGED");
			msg.push_back("");
			if (!platform::game_data_detail().empty()) {
				msg.push_back(platform::game_data_detail());
				msg.push_back("");
			}
#ifdef PLATFORM_VITA
			msg.push_back("COPY GAME.PAK TO");
			msg.push_back("UX0:DATA/FUNGER/ AGAIN");
			msg.push_back("OR REBUILD IT IF THAT FAILS");
#else
			msg.push_back("REBUILD IT WITH");
			msg.push_back("DOCKER COMPOSE RUN --RM BUNDLE");
#endif
		} else {
			msg.push_back("GAME DATA NOT FOUND");
			msg.push_back("");
#ifdef PLATFORM_VITA
			msg.push_back("COPY GAME.PAK TO");
			msg.push_back("UX0:DATA/FUNGER/");
#else
			msg.push_back("EXPECTED GAME.PAK IN");
			msg.push_back("BUILD/ OR " + platform::game_dir() + "/");
			msg.push_back("");
			msg.push_back("BUILD IT WITH");
			msg.push_back("DOCKER COMPOSE RUN --RM BUNDLE");
#endif
		}
		msg.push_back("");
		msg.push_back("PRESS ANY BUTTON TO EXIT");
		// The message font is uppercase-only (see gfx::show_fatal_error).
		for (std::string& line : msg) {
			std::transform(line.begin(), line.end(), line.begin(),
						   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
		}
		gfx::show_fatal_error(renderer, msg);
		renderer.shutdown();
		platform::shutdown();
		if (!headless) SDL_Quit();
#ifdef PLATFORM_VITA
		sceKernelExitProcess(1);
#endif
		return 1;
	}
	double t_ren = platform::now_ms();

	AudioEngine audio;
	audio.init(headless);
	double t_aud = platform::now_ms();

	JsRuntime js(renderer, audio);
	if (!js.init()) {
		platform::log_error("Failed to initialize Static Hermes runtime");
		return 1;
	}
	double t_js = platform::now_ms();
	platform::log_info("[BootProf] SDL_Init=%.1fms font=%.1fms renderer=%.1fms audio=%.1fms hermes_init=%.1fms (t=%.1fms)",
					   t_sdl - t_pool, t_font - t_sdl, t_ren - t_font, t_aud - t_ren, t_js - t_aud, t_js);

	// 1. Load JS bootstrap shim
	if (!js.eval_file(platform::shim_path(), "bootstrap.js")) {
		platform::log_error("Failed to load bootstrap.js from %s", platform::shim_path().c_str());
		return 1;
	}
	double t_shim = platform::now_ms();

	// 2. Load RPG Maker MV core scripts (in index.html order, skipping pixi.js!)
	const std::vector<std::string> core_scripts = {
		"js/libs/lz-string.js",
		"js/rpg_core.js"
	};
	for (const auto& s : core_scripts) {
		if (!js.eval_file(platform::resolve_game_path(s), s)) return 1;
	}

	// Patch rpg_core.js (Canvas renderer + native WebAudio)
	js.eval_string("window.__patchRpgCore();", "<patchRpgCore>");
	double t_core = platform::now_ms();

	const std::vector<std::string> mv_scripts = {
		"js/rpg_managers.js",
		"js/rpg_objects.js",
		"js/rpg_scenes.js",
		"js/rpg_sprites.js",
		"js/rpg_windows.js",
		"js/plugins.js",
		"js/main.js"
	};
	for (const auto& s : mv_scripts) {
		double ts0 = platform::now_ms();
		if (!js.eval_file(platform::resolve_game_path(s), s)) {
			platform::log_error("Error loading %s", s.c_str());
			return 1;
		}
		double ts1 = platform::now_ms();
		if (ts1 - ts0 >= 20.0) {
			platform::log_info("[BootProf] script %s=%.1fms", s.c_str(), ts1 - ts0);
		}
	}
	double t_mv = platform::now_ms();

	platform::log_info("[BootProf] shim=%.1fms core=%.1fms mv+plugins=%.1fms (t=%.1fms)",
					   t_shim - t_js, t_core - t_shim, t_mv - t_core, t_mv);
	platform::log_info("All core scripts & plugins loaded! Triggering window.onload -> Scene_Boot...");
	js.trigger_onload();
	double t_onload = platform::now_ms();
	platform::log_info("[BootProf] trigger_onload=%.1fms (t=%.1fms)", t_onload - t_mv, t_onload);

	// Open first available game controller (PS Vita controls or desktop gamepad)
	SDL_GameController* pad = nullptr;
	if (!headless && SDL_NumJoysticks() > 0 && SDL_IsGameController(0)) {
		pad = SDL_GameControllerOpen(0);
	}

	bool running = true;
	int frame = 0;
	double virtual_ms = platform::now_ms();
	double last_fps_ms = platform::now_ms();
#ifdef PLATFORM_VITA
	size_t last_arena_bytes = 0;
#endif
	double next_frame_ms = platform::now_ms();
	double prev_tick_ms = 0.0;
	int late_frames = 0;
	FrameStats frame_stats;
	bool stick_left = false, stick_right = false, stick_up = false, stick_down = false;

#ifdef PLATFORM_VITA
	sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
	uint32_t prev_vita_btns = 0;
	struct VitaBtnMap { uint32_t mask; int keycode; };
	const VitaBtnMap vita_map[] = {
		{ SCE_CTRL_CROSS,    90 }, // Z (OK)
		{ SCE_CTRL_CIRCLE,   88 }, // X (Cancel)
		{ SCE_CTRL_SQUARE,   16 }, // Shift (Dash)
		{ SCE_CTRL_TRIANGLE, 27 }, // Esc (Menu)
		{ SCE_CTRL_START,    27 }, // Esc (Menu)
		{ SCE_CTRL_SELECT,  116 }, // Debug Save screen
		{ SCE_CTRL_LTRIGGER, 33 }, // PageUp
		{ SCE_CTRL_RTRIGGER, 34 }, // PageDown
		{ SCE_CTRL_UP,       38 },
		{ SCE_CTRL_DOWN,     40 },
		{ SCE_CTRL_LEFT,     37 },
		{ SCE_CTRL_RIGHT,    39 },
	};
#endif

	while (running) {
		if (!headless) {
			SDL_Event ev;
			while (SDL_PollEvent(&ev)) {
				if (ev.type == SDL_QUIT) {
					running = false;
				} else if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
					int kc = sdl_key_to_dom_keycode(ev.key.keysym.sym);
					if (kc) js.dispatch_key(true, kc);
				} else if (ev.type == SDL_KEYUP) {
					int kc = sdl_key_to_dom_keycode(ev.key.keysym.sym);
					if (kc) js.dispatch_key(false, kc);
				} else if (ev.type == SDL_CONTROLLERBUTTONDOWN) {
					int kc = controller_btn_to_dom_keycode(ev.cbutton.button);
					if (kc) js.dispatch_key(true, kc);
				} else if (ev.type == SDL_CONTROLLERBUTTONUP) {
					int kc = controller_btn_to_dom_keycode(ev.cbutton.button);
					if (kc) js.dispatch_key(false, kc);
				} else if (ev.type == SDL_CONTROLLERAXISMOTION) {
					constexpr int kDeadzone = 12000;
					if (ev.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX) {
						bool l = ev.caxis.value < -kDeadzone;
						bool r = ev.caxis.value > kDeadzone;
						if (l != stick_left) { stick_left = l; js.dispatch_key(l, 37); }
						if (r != stick_right) { stick_right = r; js.dispatch_key(r, 39); }
					} else if (ev.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY) {
						bool u = ev.caxis.value < -kDeadzone;
						bool d = ev.caxis.value > kDeadzone;
						if (u != stick_up) { stick_up = u; js.dispatch_key(u, 38); }
						if (d != stick_down) { stick_down = d; js.dispatch_key(d, 40); }
					}
				} else if (ev.type == SDL_MOUSEBUTTONDOWN) {
					js.dispatch_pointer("mousedown", ev.button.x, ev.button.y);
				} else if (ev.type == SDL_MOUSEBUTTONUP) {
					js.dispatch_pointer("mouseup", ev.button.x, ev.button.y);
				}
			}
#ifdef PLATFORM_VITA
			SceCtrlData cdata{};
			if (sceCtrlPeekBufferPositive(0, &cdata, 1) >= 0) {
				uint32_t cur = cdata.buttons;
				uint32_t changed = cur ^ prev_vita_btns;
				for (const auto& m : vita_map) {
					if (changed & m.mask) {
						js.dispatch_key((cur & m.mask) != 0, m.keycode);
					}
				}
				prev_vita_btns = cur;

				// Left analog stick (0..255, center 128)
				bool l = cdata.lx < 80;
				bool r = cdata.lx > 176;
				bool u = cdata.ly < 80;
				bool d = cdata.ly > 176;
				if (l != stick_left) { stick_left = l; js.dispatch_key(l, 37); }
				if (r != stick_right) { stick_right = r; js.dispatch_key(r, 39); }
				if (u != stick_up) { stick_up = u; js.dispatch_key(u, 38); }
				if (d != stick_down) { stick_down = d; js.dispatch_key(d, 40); }
			}
#endif
			double tnow = platform::now_ms();
			// Period between consecutive frame starts: what the player actually sees,
			// including both the work and whatever the pacer waited for.
			if (prev_tick_ms > 0.0) {
				frame_stats.add(tnow - prev_tick_ms);
			}
			prev_tick_ms = tnow;
			if (frame < 5) {
				platform::log_info("MainLoop tick #%d start (t=%.1f ms)", frame, tnow);
			}
			pixel_pool::set_tick(static_cast<unsigned>(frame));
			js.tick_frame(tnow);
			double frame_dt = platform::now_ms() - tnow;
			if (frame < 5) {
				platform::log_info("MainLoop tick #%d end (dt=%.1f ms)", frame, frame_dt);
			}
			if (frame > 0 && (frame % 60) == 0) {
				double dt = (tnow - last_fps_ms) / 1000.0;
				double fps = dt > 0.0 ? (60.0 / dt) : 0.0;
				size_t mut_b = 0, file_b = 0, mut_n = 0, file_n = 0;
				js.canvas_memory_breakdown(mut_b, file_b, mut_n, file_n);
				double aud_mb = static_cast<double>(audio.memory_bytes()) / (1024.0 * 1024.0);
#ifdef PLATFORM_VITA
				struct mallinfo mi = mallinfo();
				double nl_used = static_cast<double>(static_cast<unsigned int>(mi.uordblks)) / (1024.0 * 1024.0);
				double nl_arena = static_cast<double>(static_cast<unsigned int>(mi.arena)) / (1024.0 * 1024.0);
				pixel_pool::Stats pool = pixel_pool::stats();
				platform::log_info("Heartbeat: frame=%d fps=%.1f | %s | nl=%.1f/%.1fMB pool=%.1f/%.0fMB big=%.1f c=%.1f(m=%.1f/%u,f=%.1f/%u) aud=%.1fMB",
								   frame, fps, frame_stats.summary().c_str(),
								   nl_used, nl_arena,
								   static_cast<double>(pool.used) / (1024.0 * 1024.0),
								   static_cast<double>(pool.capacity) / (1024.0 * 1024.0),
								   static_cast<double>(pool.largest_free) / (1024.0 * 1024.0),
								   static_cast<double>(mut_b + file_b) / (1024.0 * 1024.0),
								   static_cast<double>(mut_b) / (1024.0 * 1024.0), static_cast<unsigned>(mut_n),
								   static_cast<double>(file_b) / (1024.0 * 1024.0), static_cast<unsigned>(file_n),
								   aud_mb);
				// The arena tracks newlib's high-water mark, not its live bytes, and the
				// crash came at its ceiling, so log each step up next to whatever caused it.
				size_t arena_now = static_cast<size_t>(static_cast<unsigned int>(mi.arena));
				bool grew = arena_now >= last_arena_bytes + 1024 * 1024;
				if (grew || arena_now < last_arena_bytes || (frame % 1800) == 0) {
					last_arena_bytes = arena_now;
					pixel_pool::log_memory_state(grew ? "arena grew" : "periodic", 0);
				}
#else
				platform::log_info("Heartbeat: frame=%d fps=%.1f | %s | c=%.1f(m=%.1f/%u,f=%.1f/%u) aud=%.1fMB",
								   frame, fps, frame_stats.summary().c_str(),
								   static_cast<double>(mut_b + file_b) / (1024.0 * 1024.0),
								   static_cast<double>(mut_b) / (1024.0 * 1024.0), static_cast<unsigned>(mut_n),
								   static_cast<double>(file_b) / (1024.0 * 1024.0), static_cast<unsigned>(file_n),
								   aud_mb);
#endif
				frame_stats.reset();
				last_fps_ms = tnow;
			}
			// Deadline-based pacing. Sleeping for (target - work) adds the sleep on top of
			// however long the frame took, so the period drifts with the workload; pacing to a
			// moving deadline instead keeps a steady cadence. Pacing on the display's vblank
			// counter instead was tried and measured worse; see docs/SHIMS.md.
			double cap = platform::frame_cap();
			double target_ms = (cap > 0.0) ? (1000.0 / cap) : 16.6667;
			next_frame_ms += target_ms;
			double after_ms = platform::now_ms();
			if (after_ms < next_frame_ms) {
				SDL_Delay(static_cast<uint32_t>(next_frame_ms - after_ms));
				late_frames = 0;
			} else {
				// Overran the deadline: resync instead of accumulating debt, which would
				// otherwise be repaid as a burst of short frames.
				next_frame_ms = after_ms;
				// Yielding 1ms on every late frame makes a marginally-late frame worse and
				// alternates the period between the target and target+1ms, which the movement
				// speed scaler then chases. Yield periodically instead, just often enough to
				// keep the audio callback and the image-loader workers fed.
				if (++late_frames >= 8) {
					late_frames = 0;
					SDL_Delay(1);
				}
			}
		} else {
			virtual_ms += 16.6667;
			js.tick_frame(virtual_ms);
		}

		++frame;
		if (max_frames > 0 && frame >= max_frames) {
			break;
		}
	}

	if (!dump_frame_path.empty()) {
		if (renderer.dump_frame_bmp(dump_frame_path)) {
			platform::log_info("Saved frame dump to %s", dump_frame_path.c_str());
		}
	}

	if (pad) SDL_GameControllerClose(pad);
	js.shutdown();
	audio.shutdown();
	renderer.shutdown();
	pixel_pool::shutdown();
	platform::shutdown();
	if (!headless) SDL_Quit();
#ifdef PLATFORM_VITA
	sceKernelExitProcess(0);
#endif
	return 0;
}
