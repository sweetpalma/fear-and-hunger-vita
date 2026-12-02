#pragma once

#include <cstddef>

class JsRuntime;
class Renderer;

// Batched sprite renderer for the native-backed PIXI scene graph (src/shim/core/pixi.js).
// Accepts a flat packed Float32Array of sprites (kSpriteStride floats per sprite) in one JSI call,
// preserves exact submission order, and merges consecutive same-texture / same-blendMode
// axis-aligned sprites into a single SDL_RenderGeometry draw call.
class SpriteRenderer {
public:
	static constexpr size_t kSpriteStride = 15;

	void render_packed(JsRuntime& js, Renderer& renderer,
					   const float* data, size_t sprite_count) const;
};
