#include "mv/sprite_renderer.h"
#include "gfx/renderer.h"
#include "hermes/runtime.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

void SpriteRenderer::render_packed(JsRuntime& js, Renderer& renderer,
								const float* data, size_t sprite_count) const {
	if (!data || sprite_count == 0) return;

	static std::vector<Renderer::ColoredQuad> run;
	run.clear();

	int run_cid = 0;
	int run_blend = 0;

	auto flush = [&]() {
		if (run.empty()) return;
		if (Canvas2D* src = js.get_canvas(run_cid)) {
			renderer.draw_canvas_colored_batch(run_cid, *src, run.data(), run.size(), run_blend);
		}
		run.clear();
	};

	for (size_t i = 0; i < sprite_count; ++i) {
		const float* s = data + i * kSpriteStride;
		int cid = static_cast<int>(s[0]);
		if (cid <= 0) continue;

		float sx = s[1], sy = s[2], sw = s[3], sh = s[4];
		float dx = s[5], dy = s[6], dw = s[7], dh = s[8];
		float alpha = s[9];
		float rot = s[10];
		float px = s[11], py = s[12];
		uint32_t tint = static_cast<uint32_t>(s[13]);
		int blend = static_cast<int>(s[14]);

		if (alpha <= 0.001f || sw <= 0.0f || sh <= 0.0f || dw == 0.0f || dh == 0.0f) continue;

		if (std::abs(rot) > 1e-4f) {
			flush();
			if (Canvas2D* src = js.get_canvas(cid)) {
				renderer.draw_canvas(cid, *src, sx, sy, sw, sh, dx, dy, dw, dh, alpha, rot, px, py, tint, blend);
			}
			continue;
		}

		if (!run.empty() && (cid != run_cid || blend != run_blend)) {
			flush();
		}
		run_cid = cid;
		run_blend = blend;

		uint8_t tr = static_cast<uint8_t>((tint >> 16) & 0xFFu);
		uint8_t tg = static_cast<uint8_t>((tint >> 8) & 0xFFu);
		uint8_t tb = static_cast<uint8_t>(tint & 0xFFu);
		uint8_t a8 = static_cast<uint8_t>(std::max(0.0f, std::min(1.0f, alpha)) * 255.0f + 0.5f);
		run.push_back(Renderer::ColoredQuad{sx, sy, sw, sh, dx, dy, dw, dh, tr, tg, tb, a8});
	}

	flush();
}
