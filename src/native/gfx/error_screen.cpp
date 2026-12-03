#include "gfx/error_screen.h"

#include "gfx/renderer.h"
#include "platform/platform.h"

#include <SDL.h>

#include <algorithm>
#include <cstdint>

#ifdef PLATFORM_VITA
#include <psp2/ctrl.h>
#endif

namespace gfx {

namespace {

// 5x7 bitmap font. One byte per row, low 5 bits, bit 4 (0b10000) leftmost.
// Uppercase, digits and the punctuation the boot messages need.
struct Glyph {
	char ch;
	uint8_t rows[7];
};

constexpr int kGlyphW = 5;
constexpr int kGlyphH = 7;

const Glyph kFont[] = {
	{'A', {0b01110, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001}},
	{'B', {0b11110, 0b10001, 0b10001, 0b11110, 0b10001, 0b10001, 0b11110}},
	{'C', {0b01110, 0b10001, 0b10000, 0b10000, 0b10000, 0b10001, 0b01110}},
	{'D', {0b11110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b11110}},
	{'E', {0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b11111}},
	{'F', {0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b10000}},
	{'G', {0b01110, 0b10001, 0b10000, 0b10011, 0b10001, 0b10001, 0b01110}},
	{'H', {0b10001, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001}},
	{'I', {0b11111, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b11111}},
	{'J', {0b00111, 0b00010, 0b00010, 0b00010, 0b00010, 0b10010, 0b01100}},
	{'K', {0b10001, 0b10010, 0b10100, 0b11000, 0b10100, 0b10010, 0b10001}},
	{'L', {0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b11111}},
	{'M', {0b10001, 0b11011, 0b10101, 0b10001, 0b10001, 0b10001, 0b10001}},
	{'N', {0b10001, 0b11001, 0b10101, 0b10011, 0b10001, 0b10001, 0b10001}},
	{'O', {0b01110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110}},
	{'P', {0b11110, 0b10001, 0b10001, 0b11110, 0b10000, 0b10000, 0b10000}},
	{'Q', {0b01110, 0b10001, 0b10001, 0b10001, 0b10101, 0b10010, 0b01101}},
	{'R', {0b11110, 0b10001, 0b10001, 0b11110, 0b10100, 0b10010, 0b10001}},
	{'S', {0b01111, 0b10000, 0b10000, 0b01110, 0b00001, 0b00001, 0b11110}},
	{'T', {0b11111, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100}},
	{'U', {0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110}},
	{'V', {0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01010, 0b00100}},
	{'W', {0b10001, 0b10001, 0b10001, 0b10001, 0b10101, 0b11011, 0b10001}},
	{'X', {0b10001, 0b10001, 0b01010, 0b00100, 0b01010, 0b10001, 0b10001}},
	{'Y', {0b10001, 0b10001, 0b01010, 0b00100, 0b00100, 0b00100, 0b00100}},
	{'Z', {0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b10000, 0b11111}},
	{'0', {0b01110, 0b10001, 0b10011, 0b10101, 0b11001, 0b10001, 0b01110}},
	{'1', {0b00100, 0b01100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110}},
	{'2', {0b01110, 0b10001, 0b00001, 0b00010, 0b00100, 0b01000, 0b11111}},
	{'3', {0b11110, 0b00001, 0b00001, 0b01110, 0b00001, 0b00001, 0b11110}},
	{'4', {0b00010, 0b00110, 0b01010, 0b10010, 0b11111, 0b00010, 0b00010}},
	{'5', {0b11111, 0b10000, 0b11110, 0b00001, 0b00001, 0b10001, 0b01110}},
	{'6', {0b00110, 0b01000, 0b10000, 0b11110, 0b10001, 0b10001, 0b01110}},
	{'7', {0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b01000, 0b01000}},
	{'8', {0b01110, 0b10001, 0b10001, 0b01110, 0b10001, 0b10001, 0b01110}},
	{'9', {0b01110, 0b10001, 0b10001, 0b01111, 0b00001, 0b00010, 0b01100}},
	{'.', {0b00000, 0b00000, 0b00000, 0b00000, 0b00000, 0b01100, 0b01100}},
	{',', {0b00000, 0b00000, 0b00000, 0b00000, 0b01100, 0b01100, 0b01000}},
	{':', {0b00000, 0b01100, 0b01100, 0b00000, 0b01100, 0b01100, 0b00000}},
	{'/', {0b00001, 0b00001, 0b00010, 0b00100, 0b01000, 0b10000, 0b10000}},
	{'-', {0b00000, 0b00000, 0b00000, 0b11111, 0b00000, 0b00000, 0b00000}},
	{'_', {0b00000, 0b00000, 0b00000, 0b00000, 0b00000, 0b00000, 0b11111}},
	{'!', {0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b00000, 0b00100}},
	{'?', {0b01110, 0b10001, 0b00001, 0b00010, 0b00100, 0b00000, 0b00100}},
	{'\'', {0b00100, 0b00100, 0b00000, 0b00000, 0b00000, 0b00000, 0b00000}},
	{'(', {0b00010, 0b00100, 0b01000, 0b01000, 0b01000, 0b00100, 0b00010}},
	{')', {0b01000, 0b00100, 0b00010, 0b00010, 0b00010, 0b00100, 0b01000}},
};

const Glyph* find_glyph(char c) {
	for (const Glyph& g : kFont) {
		if (g.ch == c) return &g;
	}
	return nullptr;
}

// Advance between glyph origins, in unscaled font pixels (5 wide + 1 gap).
constexpr int kAdvance = kGlyphW + 1;
// Advance between baselines, in unscaled font pixels (7 tall + 5 leading).
constexpr int kLineAdvance = kGlyphH + 5;

int line_px_width(const std::string& line) {
	if (line.empty()) return 0;
	return static_cast<int>(line.size()) * kAdvance - 1;
}

void draw_lines(Renderer& renderer, const std::vector<std::string>& lines, int scale) {
	const int screen_w = renderer.logical_width();
	const int screen_h = renderer.logical_height();

	const int block_h = static_cast<int>(lines.size()) * kLineAdvance * scale;
	int y = (screen_h - block_h) / 2;
	if (y < 0) y = 0;

	std::vector<SDL_FRect> rects;
	for (const std::string& line : lines) {
		const int x0 = (screen_w - line_px_width(line) * scale) / 2;
		int x = x0;
		for (char c : line) {
			const Glyph* g = find_glyph(c);
			if (g) {
				for (int row = 0; row < kGlyphH; ++row) {
					const uint8_t bits = g->rows[row];
					// Merge horizontally adjacent lit pixels into one rect so a
					// run like the crossbar of 'E' costs one rect, not five.
					int col = 0;
					while (col < kGlyphW) {
						if (!(bits & (1 << (kGlyphW - 1 - col)))) {
							++col;
							continue;
						}
						int run = 0;
						while (col + run < kGlyphW && (bits & (1 << (kGlyphW - 1 - col - run)))) {
							++run;
						}
						SDL_FRect r;
						r.x = static_cast<float>(x + col * scale);
						r.y = static_cast<float>(y + row * scale);
						r.w = static_cast<float>(run * scale);
						r.h = static_cast<float>(scale);
						rects.push_back(r);
						col += run;
					}
				}
			}
			x += kAdvance * scale;
		}
		y += kLineAdvance * scale;
	}

	if (!rects.empty()) {
		renderer.draw_solid_rects_batch(rects.data(), rects.size(), 255, 255, 255, 255);
	}
}

// Largest integer scale that keeps the widest line inside a 90% safe area.
int pick_scale(const Renderer& renderer, const std::vector<std::string>& lines) {
	int widest = 1;
	for (const std::string& line : lines) {
		widest = std::max(widest, line_px_width(line));
	}
	const int budget_w = renderer.logical_width() * 9 / 10;
	const int budget_h = renderer.logical_height() * 9 / 10;
	const int block_h = std::max(1, static_cast<int>(lines.size()) * kLineAdvance);

	int scale = std::min(budget_w / widest, budget_h / block_h);
	return std::max(1, std::min(scale, 4));
}

} // namespace

void show_fatal_error(Renderer& renderer, const std::vector<std::string>& lines) {
	if (lines.empty()) return;

	const int scale = pick_scale(renderer, lines);

	// Headless has no display to present to and no input to wait on, but still
	// rasterises into the software framebuffer so --dump-frame can capture the
	// message. One frame, then return.
	if (renderer.is_headless()) {
		renderer.begin_frame();
		draw_lines(renderer, lines, scale);
		renderer.end_frame();
		return;
	}

	// Accept input only on a press transition. Whatever button launched the
	// game may still be held on the very first poll, which would otherwise
	// dismiss the message before it was ever on screen.
#ifdef PLATFORM_VITA
	sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
	uint32_t prev_btns = 0;
	{
		SceCtrlData cdata{};
		if (sceCtrlPeekBufferPositive(0, &cdata, 1) >= 0) prev_btns = cdata.buttons;
	}
#endif

	bool dismissed = false;
	while (!dismissed) {
		renderer.begin_frame();
		draw_lines(renderer, lines, scale);
		renderer.end_frame();

		SDL_Event ev;
		while (SDL_PollEvent(&ev)) {
			if (ev.type == SDL_QUIT ||
				(ev.type == SDL_KEYDOWN && !ev.key.repeat) ||
				ev.type == SDL_CONTROLLERBUTTONDOWN ||
				ev.type == SDL_JOYBUTTONDOWN ||
				ev.type == SDL_MOUSEBUTTONDOWN) {
				dismissed = true;
			}
		}
#ifdef PLATFORM_VITA
		SceCtrlData cdata{};
		if (sceCtrlPeekBufferPositive(0, &cdata, 1) >= 0) {
			const uint32_t cur = cdata.buttons;
			if (cur & ~prev_btns) dismissed = true;
			prev_btns = cur;
		}
#endif
		SDL_Delay(16);
	}
}

} // namespace gfx
