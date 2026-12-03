#pragma once

#include <string>
#include <vector>

class Renderer;

namespace gfx {

// Draws centred white text on black and blocks until the player presses
// something (or closes the window), then returns.
//
// This runs before any JS has been evaluated, and is used for failures that
// stop the game from booting at all -- missing game.pak above all. That case
// rules out every asset-backed way of drawing: the TTFs the game renders text
// with live inside game.pak too, so Canvas2D has no font loaded. The glyphs
// here are therefore a built-in 5x7 bitmap font rasterised as solid rects,
// which depends on nothing but the Renderer being up.
//
// Only the characters in the font table render; anything else (including
// lowercase) comes out blank, so keep messages uppercase. Blank lines are
// vertical spacing. When the renderer is headless it rasterises a single frame
// into the software framebuffer (so --dump-frame can capture it) and returns
// immediately instead of waiting for input.
void show_fatal_error(Renderer& renderer, const std::vector<std::string>& lines);

} // namespace gfx
