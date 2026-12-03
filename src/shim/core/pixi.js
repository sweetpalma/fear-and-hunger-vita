	// ===================================================================
	// pixi.js - native-backed PixiJS v4 replacement
	// ===================================================================

	// --- Lightweight Native PIXI v4 Scene-Graph Implementation ---
	var PIXI = {};
	PIXI.RENDERER_TYPE = { UNKNOWN: 0, WEBGL: 1, CANVAS: 2 };
	PIXI.SCALE_MODES = { LINEAR: 0, NEAREST: 1 };
	PIXI.WRAP_MODES = { CLAMP: 0, REPEAT: 1, MIRRORED_REPEAT: 2 };
	PIXI.GC_MODES = { AUTO: 0, MANUAL: 1 };
	PIXI.BLEND_MODES = { NORMAL: 0, ADD: 1, MULTIPLY: 2, SCREEN: 3 };
	PIXI.blendModes = PIXI.BLEND_MODES;
	PIXI.settings = { SCALE_MODE: 0, GC_MODE: 0 };
	PIXI.utils = { skipHello: function() {} };
	PIXI.dontSayHello = function() {};
	PIXI.glCore = { GLTexture: function() {}, VertexArrayObject: { FORCE_NATIVE: true } };

	function Point(x, y) { this.x = x || 0; this.y = y || 0; }
	Point.prototype.set = function(x, y) { this.x = x || 0; this.y = (y === undefined) ? this.x : y; };
	Point.prototype.copy = function(p) { this.x = p.x; this.y = p.y; };
	PIXI.Point = Point;
	PIXI.ObservablePoint = Point;

	function Rectangle(x, y, w, h) {
		this.x = x || 0; this.y = y || 0; this.width = w || 0; this.height = h || 0;
	}
	Rectangle.emptyRectangle = new Rectangle(0, 0, 0, 0);
	Rectangle.prototype.clone = function() { return new Rectangle(this.x, this.y, this.width, this.height); };
	PIXI.Rectangle = Rectangle;

	function BaseTexture(source) {
		this.source = source || null;
		this.width = source ? source.width : 0;
		this.height = source ? source.height : 0;
		this.hasLoaded = !!source;
		this.scaleMode = 0;
		this.mipmap = false;
	}
	BaseTexture.prototype.update = function() {
		if (this.source) {
			this.width = this.source.width;
			this.height = this.source.height;
		}
	};
	BaseTexture.prototype.destroy = function() {
		if (this.source && this.source._id) {
			__native.canvasDestroy(this.source._id);
			this.source._id = 0;
		}
		this.source = null;
	};
	PIXI.BaseTexture = BaseTexture;

	function Texture(baseTexture, frame) {
		this.baseTexture = baseTexture || new BaseTexture(null);
		this.frame = frame ? frame.clone() : new Rectangle(0, 0, this.baseTexture.width, this.baseTexture.height);
		this._frame = this.frame;
		this.orig = this.frame.clone();
		this.trim = null;
		this.valid = true;
	}
	Texture.EMPTY = new Texture(new BaseTexture(null), new Rectangle(0, 0, 0, 0));
	Texture.fromCanvas = function(canvas) { return new Texture(new BaseTexture(canvas)); };
	Texture.prototype._updateUvs = function() {};
	Texture.prototype.update = function() { this.baseTexture.update(); };
	Texture.prototype.destroy = function(destroyBase) {
		if (destroyBase && this.baseTexture) this.baseTexture.destroy();
	};
	PIXI.Texture = Texture;

	function RenderTexture(w, h) {
		var c = new HTMLCanvasElement();
		c.width = w || 1;
		c.height = h || 1;
		Texture.call(this, new BaseTexture(c));
		this.baseTexture._canvasRenderTarget = { canvas: c };
	}
	RenderTexture.prototype = Object.create(Texture.prototype);
	RenderTexture.create = function(w, h) { return new RenderTexture(w, h); };
	PIXI.RenderTexture = RenderTexture;

	function Container() {
		this.children = [];
		this.parent = null;
		this.position = new Point(0, 0);
		this.scale = new Point(1, 1);
		this.pivot = new Point(0, 0);
		this.rotation = 0;
		this.alpha = 1;
		this.visible = true;
		this.renderable = true;
		this.worldAlpha = 1;
		this.worldTransform = { identity: function() {} };
		this.filterArea = null;
		this.filters = null;
		this.mask = null;
	}
	Object.defineProperty(Container.prototype, 'x', {
		get: function() { return this.position.x; },
		set: function(v) { this.position.x = v; }
	});
	Object.defineProperty(Container.prototype, 'y', {
		get: function() { return this.position.y; },
		set: function(v) { this.position.y = v; }
	});
	Container.prototype.addChild = function(child) {
		if (!child) return child;
		if (child.parent) child.parent.removeChild(child);
		child.parent = this;
		this.children.push(child);
		return child;
	};
	Container.prototype.addChildAt = function(child, index) {
		if (!child) return child;
		if (child.parent) child.parent.removeChild(child);
		child.parent = this;
		this.children.splice(index, 0, child);
		return child;
	};
	Container.prototype.removeChild = function(child) {
		var i = this.children.indexOf(child);
		if (i >= 0) {
			this.children.splice(i, 1);
			child.parent = null;
		}
		return child;
	};
	Container.prototype.removeChildren = function(begin, end) {
		var b = begin || 0;
		var e = (end === undefined) ? this.children.length : end;
		var removed = this.children.splice(b, e - b);
		for (var i = 0; i < removed.length; i++) removed[i].parent = null;
		return removed;
	};
	function _baseUpdateTransform() {
		var ch = this.children;
		for (var i = 0, len = ch.length; i < len; i++) {
			var c = ch[i];
			if (!c || !c.visible) continue;
			if (c._isWindow && c.openness <= 0) continue;
			var fn = c.updateTransform;
			if (fn === _baseUpdateTransform) {
				if (c.children && c.children.length > 0) fn.call(c);
			} else if (typeof fn === 'function') {
				fn.call(c);
			}
		}
	}
	Container.prototype.updateTransform = _baseUpdateTransform;
	Container.prototype.renderCanvas = function() {};
	Container.prototype.renderWebGL = function() {};
	Container.prototype.on = function() { return this; };
	Container.prototype.off = function() { return this; };
	Container.prototype.emit = function() { return false; };
	Container.prototype.destroy = function() { this.children = []; };
	PIXI.Container = Container;
	PIXI.DisplayObjectContainer = Container;

	function Sprite(texture) {
		Container.call(this);
		this.texture = texture || Texture.EMPTY;
		this.anchor = new Point(0, 0);
		this.tint = 0xFFFFFF;
		this.blendMode = 0;
		this._width = 0;
		this._height = 0;
	}
	Sprite.prototype = Object.create(Container.prototype);
	Sprite.prototype.constructor = Sprite;
	Sprite.prototype._mvType = 1;
	Object.defineProperty(Sprite.prototype, 'width', {
		get: function() { return Math.abs(this.scale.x) * (this.texture ? this.texture.frame.width : 0); },
		set: function(v) {
			var tw = this.texture ? this.texture.frame.width : 0;
			this.scale.x = tw > 0 ? v / tw : 1;
		}
	});
	Object.defineProperty(Sprite.prototype, 'height', {
		get: function() { return Math.abs(this.scale.y) * (this.texture ? this.texture.frame.height : 0); },
		set: function(v) {
			var th = this.texture ? this.texture.frame.height : 0;
			this.scale.y = th > 0 ? v / th : 1;
		}
	});
	Sprite.prototype._renderCanvas = function() {};
	Sprite.prototype._renderWebGL = function() {};
	PIXI.Sprite = Sprite;

	// TilingSprite
	function TilingSprite(texture, width, height) {
		Sprite.call(this, texture);
		this._width = width || 100;
		this._height = height || 100;
		this.tilePosition = new Point(0, 0);
		this.tileScale = new Point(1, 1);
	}
	TilingSprite.prototype = Object.create(Sprite.prototype);
	TilingSprite.prototype.constructor = TilingSprite;
	TilingSprite.prototype._mvType = 2;
	Object.defineProperty(TilingSprite.prototype, 'width', {
		get: function() { return this._width; },
		set: function(v) { this._width = v; }
	});
	Object.defineProperty(TilingSprite.prototype, 'height', {
		get: function() { return this._height; },
		set: function(v) { this._height = v; }
	});
	PIXI.extras = { TilingSprite: TilingSprite, PictureTilingSprite: TilingSprite };

	// Graphics (for ScreenSprite, WindowLayer masks, etc.)
	function Graphics() {
		Container.call(this);
		this._shapes = [];
		this.graphicsData = [];
		this._fillColor = 0;
		this._fillAlpha = 0;
	}
	Graphics.prototype = Object.create(Container.prototype);
	Graphics.prototype.constructor = Graphics;
	Graphics.prototype._mvType = 3;
	Graphics.prototype.clear = function() { this._shapes = []; this.graphicsData = []; return this; };
	Graphics.prototype.beginFill = function(color, alpha) {
		this._fillColor = color || 0;
		this._fillAlpha = (alpha === undefined) ? 1 : alpha;
		return this;
	};
	Graphics.prototype.endFill = function() { return this; };
	Graphics.prototype.drawRect = function(x, y, w, h) {
		var rect = new Rectangle(x, y, w, h);
		this._shapes.push({ x: x, y: y, w: w, h: h, color: this._fillColor, alpha: this._fillAlpha });
		this.graphicsData.push({ shape: rect });
		return this;
	};
	Graphics.prototype.lineStyle = function() { return this; };
	PIXI.Graphics = Graphics;

	// Filter stubs (keeps FilterController & ToneFilter happy without WebGL shaders)
	function Filter() { this.enabled = true; this.uniforms = {}; }
	function ColorMatrixFilter() { Filter.call(this); }
	ColorMatrixFilter.prototype = Object.create(Filter.prototype);
	ColorMatrixFilter.prototype.reset = function() {};
	ColorMatrixFilter.prototype.hue = function() {};
	ColorMatrixFilter.prototype.saturate = function() {};
	ColorMatrixFilter.prototype.brightness = function() {};
	ColorMatrixFilter.prototype._loadMatrix = function() {};
	PIXI.Filter = Filter;
	PIXI.filters = {
		ColorMatrixFilter: ColorMatrixFilter,
		VoidFilter: Filter,
		BlurFilter: Filter,
		DisplacementFilter: Filter,
		NoiseFilter: Filter,
		AlphaFilter: Filter
	};

	// Minimal PIXI.tilemap stub (RPG Maker MV uses Canvas Tilemap when renderer is Canvas)
	PIXI.tilemap = {
		TileRenderer: { SCALE_MODE: 0, DO_CLEAR: true },
		CompositeRectTileLayer: Container,
		RectTileLayer: Container,
		ZLayer: Container
	};

	// Scene-graph recursive renderer -> batched __native.renderSpriteBatch / renderRect
	var _renderDrawCount = 0;
	var _hasSpriteBatch = (typeof __native.renderSpriteBatch === 'function' && typeof Float32Array === 'function');
	var _batchCap = 512;
	var _batchStride = 15;
	var _batchBuf = _hasSpriteBatch ? new Float32Array(_batchCap * _batchStride) : null;
	var _batchCount = 0;

	function _flushSpriteBatch() {
		if (_batchCount > 0) {
			__native.renderSpriteBatch(_batchBuf.buffer, _batchCount);
			_batchCount = 0;
		}
	}

	function _queueSprite(cid, sx, sy, sw, sh, dx, dy, dw, dh, alpha, rot, px, py, tint, blend) {
		_renderDrawCount++;
		if (!_hasSpriteBatch) {
			__native.renderDraw(cid, sx, sy, sw, sh, dx, dy, dw, dh, alpha, rot, px, py, tint, blend);
			return;
		}
		if (_batchCount >= _batchCap) _flushSpriteBatch();
		var o = _batchCount * _batchStride;
		var b = _batchBuf;
		b[o]      = cid;
		b[o + 1]  = sx;
		b[o + 2]  = sy;
		b[o + 3]  = sw;
		b[o + 4]  = sh;
		b[o + 5]  = dx;
		b[o + 6]  = dy;
		b[o + 7]  = dw;
		b[o + 8]  = dh;
		b[o + 9]  = alpha;
		b[o + 10] = rot;
		b[o + 11] = px;
		b[o + 12] = py;
		b[o + 13] = tint;
		b[o + 14] = blend;
		_batchCount++;
	}

	function _renderNode(node, px, py, sx, sy, alpha) {
		if (!node || !node.visible) return;
		if (node._isWindow && node.openness <= 0) return;
		var sc = node.scale;
		if (sc && (Math.abs(sc.x) < 1e-4 || Math.abs(sc.y) < 1e-4)) return;
		var curAlpha = alpha * (node.alpha === undefined ? 1 : node.alpha);
		if (curAlpha <= 0.001) return;

		var pos = node.position;
		var piv = node.pivot;
		var nx = px + (pos ? pos.x : (node.x || 0)) * sx - (piv ? piv.x * sx : 0);
		var ny = py + (pos ? pos.y : (node.y || 0)) * sy - (piv ? piv.y * sy : 0);
		var nsx = sx * (sc ? sc.x : 1);
		var nsy = sy * (sc ? sc.y : 1);

		// GPU Tilemap layer (bypasses 912x720 software Tilemap canvases completely)
		if (node._gpuTileLayer !== undefined && node._tilemap) {
			var tm = node._tilemap;
			if (tm.bitmaps) {
				var bids = tm._gpuBitmapIds || (tm._gpuBitmapIds = [0,0,0,0,0,0,0,0,0]);
				for (var bi = 0; bi < 9; bi++) {
					var bm = tm.bitmaps[bi];
					if (bm) {
						var cid = (bm.__canvas && bm.__canvas._id) || (bm._image && bm._image._id) || 0;
						bids[bi] = cid;
					} else {
						bids[bi] = 0;
					}
				}
				if (tm._gpuFlagsRef !== tm.flags && tm.flags) {
					tm._gpuFlagsRef = tm.flags;
					__native.tilemapSetFlags(tm.flags);
				}
				_flushSpriteBatch();
				_renderDrawCount++;
				__native.renderTilemap(
					node._gpuTileLayer,
					tm.origin ? tm.origin.x : 0,
					tm.origin ? tm.origin.y : 0,
					tm.animationFrame || 0,
					!!tm.horizontalWrap,
					!!tm.verticalWrap,
					nx, ny, curAlpha, bids
				);
			}
			return;
		}
		// GPU Lightmap layer (replaces TerraxLighting's 866x630 software lightmask)
		if (node._gpuLightmask && typeof node._renderGpuLights === 'function') {
			_flushSpriteBatch();
			_renderDrawCount++;
			node._renderGpuLights();
			return;
		}
		var mt = node._mvType;
		// Graphics shapes (e.g. ScreenSprite fade)
		if (mt === 3 && node._shapes.length > 0 && !node.isMask) {
			_flushSpriteBatch();
			for (var s = 0; s < node._shapes.length; s++) {
				var sh = node._shapes[s];
				var r = (sh.color >> 16) & 0xFF;
				var g = (sh.color >> 8) & 0xFF;
				var b = sh.color & 0xFF;
				var a = Math.round(sh.alpha * curAlpha * 255);
				__native.renderRect(nx + sh.x * nsx, ny + sh.y * nsy, sh.w * nsx, sh.h * nsy, r, g, b, a);
			}
		}
		// TilingSprite
		else if (mt === 2 && node.texture && node.texture.baseTexture && node.texture.baseTexture.source) {
			var src = node.texture.baseTexture.source;
			var fr = node.texture.frame;
			if (src._id && fr.width > 1 && fr.height > 1) {
				var tw = fr.width * (node.tileScale ? node.tileScale.x : 1) * nsx;
				var th = fr.height * (node.tileScale ? node.tileScale.y : 1) * nsy;
				var totalW = (node._width || 0) * nsx;
				var totalH = (node._height || 0) * nsy;
				if (tw >= 4 && th >= 4 && totalW > 0 && totalH > 0) {
					var ox = ((node.tilePosition.x * nsx) % tw + tw) % tw;
					if (ox > 0) ox -= tw;
					var oy = ((node.tilePosition.y * nsy) % th + th) % th;
					if (oy > 0) oy -= th;
					var invTw = fr.width / tw;
					var invTh = fr.height / th;
					var tsTint = node.tint === undefined ? 0xFFFFFF : node.tint;
					var tsBlend = node.blendMode || 0;
					for (var ty = oy; ty < totalH; ty += th) {
						var y0 = ty < 0 ? 0 : ty;
						var y1 = ty + th > totalH ? totalH : ty + th;
						var dhT = y1 - y0;
						if (dhT <= 0.5) continue;
						var syT = fr.y + (y0 - ty) * invTh;
						var shT = dhT * invTh;
						for (var tx = ox; tx < totalW; tx += tw) {
							var x0 = tx < 0 ? 0 : tx;
							var x1 = tx + tw > totalW ? totalW : tx + tw;
							var dwT = x1 - x0;
							if (dwT <= 0.5) continue;
							var sxT = fr.x + (x0 - tx) * invTw;
							var swT = dwT * invTw;
							_queueSprite(
								src._id, sxT, syT, swT, shT,
								nx + x0, ny + y0, dwT, dhT,
								curAlpha, 0, 0, 0, tsTint, tsBlend
							);
						}
					}
				}
			}
		}
		// Regular Sprite
		else if (mt === 1 && node.texture && node.texture.baseTexture && node.texture.baseTexture.source) {
			var src2 = node.texture.baseTexture.source;
			var fr2 = node.texture.frame;
			if (src2._id && fr2.width > 0 && fr2.height > 0) {
				var dw = fr2.width * nsx;
				var dh = fr2.height * nsy;
				var ax = (node.anchor ? node.anchor.x : 0) * dw;
				var ay = (node.anchor ? node.anchor.y : 0) * dh;
				var rx = nx - ax;
				var ry = ny - ay;
				// Viewport culling (skip completely off-screen sprites)
				var absW = dw < 0 ? -dw : dw;
				var absH = dh < 0 ? -dh : dh;
				if (rx + absW >= -64 && rx <= 880 && ry + absH >= -64 && ry <= 688) {
					var tint = node.tint === undefined ? 0xFFFFFF : node.tint;
					var tone = node._colorTone;
					if (tone && (tone[0] < 0 || tone[1] < 0 || tone[2] < 0)) {
						var tr = Math.max(0, Math.min(255, ((tint >> 16) & 255) + tone[0]));
						var tg = Math.max(0, Math.min(255, ((tint >> 8) & 255) + tone[1]));
						var tb = Math.max(0, Math.min(255, (tint & 255) + tone[2]));
						tint = (tr << 16) | (tg << 8) | tb;
					}
					_queueSprite(
						src2._id, fr2.x, fr2.y, fr2.width, fr2.height,
						rx, ry, dw, dh,
						curAlpha, node.rotation || 0, ax, ay,
						tint,
						node.blendMode || 0
					);
					var bc = node._blendColor;
					if (bc && bc[3] > 2) {
						var bcAlpha = curAlpha * (bc[3] / 255);
						if (bcAlpha > 0.004) {
							var bcTint = ((bc[0] & 255) << 16) | ((bc[1] & 255) << 8) | (bc[2] & 255);
							_queueSprite(
								src2._id, fr2.x, fr2.y, fr2.width, fr2.height,
								rx, ry, dw, dh,
								bcAlpha, node.rotation || 0, ax, ay,
								bcTint,
								1 // SDL_BLENDMODE_ADD: silhouette flash with zero bounding box
							);
						}
					}
				}
			}
		}

		var children = node.children;
		if (children && children.length > 0) {
			for (var i = 0; i < children.length; i++) {
				// Skip invisible children here rather than in the callee: a dense map keeps
				// ~110 culled Sprite_Characters in the tilemap, and this saves a call plus the
				// entry checks for each of them every frame.
				var child = children[i];
				if (!child || !child.visible) continue;
				_renderNode(child, nx, ny, nsx, nsy, curAlpha);
			}
		}
	}

	function NativeRenderer(width, height, options) {
		this.type = PIXI.RENDERER_TYPE.CANVAS;
		this.width = width || 816;
		this.height = height || 624;
		this.view = (options && options.view) || new HTMLCanvasElement();
		this.plugins = { tilemap: { tileAnim: [0, 0] } };
		this.textureGC = { maxIdle: 3600, run: function() {} };
	}
	NativeRenderer.prototype.resize = function(w, h) { this.width = w; this.height = h; };
	var _renProf = { frames: 0, xform: 0, begin: 0, walk: 0, end: 0, draws: 0 };
	NativeRenderer.prototype.render = function(stage, renderTexture) {
		if (renderTexture) return; // offscreen snapshot skipped for now
		if (!MV.config.profile) {
			// Production path: no timers, no log. Same calls as the profiled path below.
			if (stage && typeof stage.updateTransform === 'function') {
				stage.updateTransform();
			}
			__native.renderBegin();
			_batchCount = 0;
			_renderNode(stage, 0, 0, 1, 1, 1);
			_flushSpriteBatch();
			__native.renderEnd();
			return;
		}
		var t0 = __native.now();
		if (stage && typeof stage.updateTransform === 'function') {
			stage.updateTransform();
		}
		var t1 = __native.now();
		__native.renderBegin();
		var t2 = __native.now();
		_renderDrawCount = 0;
		_batchCount = 0;
		_renderNode(stage, 0, 0, 1, 1, 1);
		_flushSpriteBatch();
		var t3 = __native.now();
		__native.renderEnd();
		var t4 = __native.now();
		_renProf.xform += (t1 - t0);
		_renProf.begin += (t2 - t1);
		_renProf.walk += (t3 - t2);
		_renProf.end += (t4 - t3);
		_renProf.draws += _renderDrawCount;
		_renProf.frames++;
		if (_renProf.frames >= 60) {
			var n = _renProf.frames;
			console.log('RenProf: xform=' + (_renProf.xform / n).toFixed(1) +
				'ms begin=' + (_renProf.begin / n).toFixed(1) +
				'ms walk+draw=' + (_renProf.walk / n).toFixed(1) +
				'ms present=' + (_renProf.end / n).toFixed(1) +
				'ms draws/f=' + Math.round(_renProf.draws / n));
			_renProf.frames = 0; _renProf.xform = 0; _renProf.begin = 0; _renProf.walk = 0; _renProf.end = 0; _renProf.draws = 0;
		}
	};
	PIXI.CanvasRenderer = NativeRenderer;
	PIXI.WebGLRenderer = NativeRenderer;
	PIXI.autoDetectRenderer = function(w, h, opts) { return new NativeRenderer(w, h, opts); };

	global.PIXI = PIXI;
