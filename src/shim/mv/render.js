	// ===================================================================
	// render.js - GPU tilemap, lighting, sprite culling
	// ===================================================================

	MV.patch({
		id: 'render.pictures',
		phase: 'onload',
		kind: 'transparent',
		patches: [
			'Spriteset_Base.prototype.createPictures',
			'Spriteset_Base.prototype._syncActivePictures',
			'Spriteset_Base.prototype.update',
			'Sprite_Picture.prototype.update'
		]
	}, function () {
		// Lazy Sprite_Picture allocation: MV creates 100 Sprite_Picture objects on every map/menu
		// transition even when 0-3 pictures are active! Create them on-demand in z-order instead.
		if (typeof global.Spriteset_Base === 'function' && global.Spriteset_Base.prototype.createPictures) {
			global.Spriteset_Base.prototype.createPictures = function() {
				var g = global.Graphics;
				var width = g.boxWidth;
				var height = g.boxHeight;
				var x = (g.width - width) / 2;
				var y = (g.height - height) / 2;
				this._pictureContainer = new global.Sprite();
				this._pictureContainer.setFrame(x, y, width, height);
				this._vitaPicSprites = {};
				this._syncActivePictures();
				this.addChild(this._pictureContainer);
			};
			global.Spriteset_Base.prototype._syncActivePictures = function() {
				if (!this._pictureContainer || typeof $gameScreen === 'undefined' || !$gameScreen || !$gameScreen._pictures) return;
				var pics = $gameScreen._pictures;
				var map = this._vitaPicSprites || (this._vitaPicSprites = {});
				var added = false;
				for (var i = 1; i < pics.length; i++) {
					if (pics[i] && !map[i]) {
						var sp = new global.Sprite_Picture(i);
						map[i] = sp;
						this._pictureContainer.addChild(sp);
						added = true;
					}
				}
				if (added && this._pictureContainer.children.length > 1) {
					this._pictureContainer.children.sort(function(a, b) {
						return (a._pictureId || 0) - (b._pictureId || 0);
					});
				}
			};
			var _origSbUpdate = global.Spriteset_Base.prototype.update;
			global.Spriteset_Base.prototype.update = function() {
				this._syncActivePictures();
				_origSbUpdate.call(this);
			};
		}

		// Fast-path empty Sprite_Picture updates (RPG Maker MV creates 100 Sprite_Picture objects per map!)
		if (typeof global.Sprite_Picture === 'function') {
			var _origSprPicUpdate = global.Sprite_Picture.prototype.update;
			global.Sprite_Picture.prototype.update = function() {
				var pic = (typeof $gameScreen !== 'undefined' && $gameScreen) ? $gameScreen.picture(this._pictureId) : null;
				if (!pic && !this.visible) return;
				_origSprPicUpdate.call(this);
			};
		}
	});

	MV.patch({
		id: 'render.lazy-character-sprites',
		phase: 'onload',
		configFlag: 'lazyCharacterSprites',
		kind: 'approximation',
		patches: [
			'Spriteset_Map.prototype.createCharacters',
			'Game_CharacterBase.prototype.setImage',
			'Game_CharacterBase.prototype.setTileImage',
			'Game_CharacterBase.prototype.requestAnimation',
			'Game_Character.prototype.requestBalloon'
		]
	}, function () {
		// About half the events on a dense map exist purely as triggers or light markers and have
		// no graphic on ANY page (161 of 328 on Map001). RPG Maker MV still builds a
		// Sprite_Character for each, which then costs an update() call and a scene-graph node
		// every frame forever. Skip those sprites and create them on demand if the event ever
		// actually needs to draw something (a graphic set by a move route, a balloon, or an
		// animation).
		if (typeof global.Spriteset_Map !== 'function' || typeof global.Sprite_Character !== 'function') return;

		function _needsSprite(ev) {
			var data = ev && ev.event && ev.event();
			var pages = data && data.pages;
			if (!pages) return true;
			for (var i = 0; i < pages.length; i++) {
				var img = pages[i] && pages[i].image;
				if (!img) continue;
				if (img.characterName || img.tileId) return true;
			}
			return false;
		}

		// eventId -> true while that event's sprite is still missing. Kept in the closure so
		// nothing is written onto Game_Event instances (they are serialized into saves), and so
		// the on-demand hooks below are O(1) for the common "already has a sprite" case.
		var _missing = null;

		global.Spriteset_Map.prototype.createCharacters = function() {
			this._characterSprites = [];
			this._mvLazyChars = true;
			_missing = Object.create(null);
			var skipped = 0;
			var evs = global.$gameMap.events();
			for (var i = 0; i < evs.length; i++) {
				var ev = evs[i];
				if (_needsSprite(ev)) {
					this._characterSprites.push(new global.Sprite_Character(ev));
				} else {
					_missing[ev._eventId] = true;
					skipped++;
				}
			}
			var vehicles = global.$gameMap.vehicles();
			for (var v = 0; v < vehicles.length; v++) {
				this._characterSprites.push(new global.Sprite_Character(vehicles[v]));
			}
			var followers = global.$gamePlayer.followers();
			var fList = (followers && followers._data) || followers;
			if (fList && fList.length) {
				for (var k = fList.length - 1; k >= 0; k--) {
					this._characterSprites.push(new global.Sprite_Character(fList[k]));
				}
			}
			this._characterSprites.push(new global.Sprite_Character(global.$gamePlayer));
			for (var j = 0; j < this._characterSprites.length; j++) {
				this._tilemap.addChild(this._characterSprites[j]);
			}
			if (skipped > 0) {
				console.log('Lazy character sprites: skipped ' + skipped + ' of ' + evs.length +
					' graphic-less events');
			}
		};

		// Give a skipped event a sprite once it actually has something to draw. Tilemap
		// _sortChildren re-sorts by z/y, so appending is fine for draw order.
		function _ensureSprite(ch) {
			var id = ch._eventId;
			if (_missing === null || id === undefined || !_missing[id]) return;
			var scene = global.SceneManager && global.SceneManager._scene;
			var ss = scene && scene._spriteset;
			if (!ss || !ss._mvLazyChars || !ss._characterSprites || !ss._tilemap) return;
			delete _missing[id];
			var sp = new global.Sprite_Character(ch);
			// Sprite_Character sets z only in updatePosition, and initMembers leaves it
			// undefined. Tilemap._compareChildOrder does `a.z - b.z`, so an unset z yields NaN
			// and an inconsistent comparator, which lets Array.prototype.sort return an
			// arbitrary order -- misplacing the z=0/z=4 tile layers against the sprites. Seed
			// it now, before this sprite can be part of a sort.
			sp.z = (typeof ch.screenZ === 'function') ? ch.screenZ() : 3;
			ss._characterSprites.push(sp);
			ss._tilemap.addChild(sp);
		}

		// setImage('', 0) runs for every event on every page refresh, so only react when the
		// event is actually given a graphic.
		function _hookImage(proto, name) {
			if (!proto || typeof proto[name] !== 'function') return;
			var orig = proto[name];
			proto[name] = function(a) {
				var r = orig.apply(this, arguments);
				if (a && this._eventId !== undefined) _ensureSprite(this);
				return r;
			};
		}
		function _hookRequest(proto, name) {
			if (!proto || typeof proto[name] !== 'function') return;
			var orig = proto[name];
			proto[name] = function() {
				var r = orig.apply(this, arguments);
				if (this._eventId !== undefined) _ensureSprite(this);
				return r;
			};
		}
		if (global.Game_CharacterBase) {
			_hookImage(global.Game_CharacterBase.prototype, 'setImage');
			_hookImage(global.Game_CharacterBase.prototype, 'setTileImage');
			_hookRequest(global.Game_CharacterBase.prototype, 'requestAnimation');
		}
		if (global.Game_Character) {
			_hookRequest(global.Game_Character.prototype, 'requestBalloon');
		}
	});

	MV.patch({
		id: 'render.character-cull',
		phase: 'onload',
		configFlag: 'cullSprites',
		kind: 'approximation',
		patches: ['Sprite_Character.prototype.update']
	}, function () {
		// Unified viewport culling + 30Hz stationary throttle for Sprite_Character events
		if (typeof global.Sprite_Character === 'function') {
			var _origSprCharUpdate = global.Sprite_Character.prototype.update;
			var _sprCharTick = 0;
			// Captured once: Graphics.frameCount drives the off-screen re-test stagger. If it
			// is somehow unavailable the throttle is simply disabled rather than risking a
			// TypeError in a per-sprite, per-frame path.
			var MVGraphics = global.Graphics;
			var _offThrottle = !!(MVGraphics && typeof MVGraphics.frameCount === 'number');

			global.Sprite_Character.prototype.update = function() {
				var ch = this._character;
				if (ch && ch._eventId !== undefined && this._vitaInited && global.$gameMap) {
					// Already off-screen and invisible: re-test only every 4th frame, staggered
					// by event id. The camera moves at most ~0.25 tiles/frame and the viewport
					// test below carries a 2-tile margin, so a sprite cannot come into view
					// unnoticed; a fresh spriteset (_vitaInited false) always takes the full path.
					if (this._mvOffScreen && _offThrottle &&
						((ch._eventId + MVGraphics.frameCount) & 3) !== 0) {
						return;
					}
					var map = global.$gameMap;
					var dx = ch._realX - map._displayX;
					var dy = ch._realY - map._displayY;
					var noAnim = (!this._animationSprites || this._animationSprites.length === 0) && !this._balloonSprite;
					if ((dx < -2 || dx > 19 || dy < -2 || dy > 15) && noAnim) {
						this.visible = false;
						this._mvOffScreen = true;
						return;
					}
					var justAppeared = false;
					if (this._mvOffScreen) {
						this._mvOffScreen = false;
						// Take the full path this frame: visible is only restored by
						// Sprite_Base.updateVisibility, so returning early via the stationary
						// throttle below would leave a sprite that has just come back into view
						// invisible for up to three frames.
						justAppeared = true;
					}
					// Invisible trigger/light events with no graphic and no balloon/animation.
					// Tested *after* the cheap viewport check rather than before it: since
					// render.lazy-character-sprites stopped creating sprites for events with no
					// graphic on any page, this branch almost never fires, so paying its six
					// property reads for every sprite every frame was pure overhead.
					if (!ch._characterName && !ch._tileId && !this._characterName && !this._tileId &&
						!ch._balloonId && !ch._animationId && noAnim) {
						this.visible = false;
						return;
					}
					// For stationary visible events, update screen X/Y every frame (smooth scrolling)
					// and full bitmap/frame/animation logic every 2nd frame (animated) or 4th frame (static).
					// Always take the full path immediately if the event's graphic/direction/pattern changed
					// (e.g. picking up a mushroom or opening a door), and phase by Graphics.frameCount
					// (NOT a per-sprite counter, which aliases with even sprite counts and starves sprites!).
					if (!justAppeared && !ch.isMoving() && !ch.isJumping() && noAnim &&
						!ch._balloonId && !ch._animationId &&
						this._characterName === ch._characterName &&
						this._characterIndex === ch._characterIndex &&
						this._tileId === ch._tileId &&
						this._mvDir === ch._direction &&
						this._mvPat === ch._pattern) {
						var mask = ch._stepAnime ? 1 : 3;
						var tick = _offThrottle ? MVGraphics.frameCount : (++_sprCharTick);
						if (((ch._eventId + tick) & mask) !== 0) {
							if (!map.isLoopHorizontal() && !map.isLoopVertical()) {
								var tw = map.tileWidth();
								var th = map.tileHeight();
								var sy = (ch._tileId > 0 || ch._isObjectCharacter) ? 0 : 6;
								this.position.x = Math.round(dx * tw + tw * 0.5);
								this.position.y = Math.round(dy * th + th - sy);
							} else {
								this.position.x = ch.screenX();
								this.position.y = ch.screenY();
							}
							return;
						}
					}
				}
				this._vitaInited = true;
				_origSprCharUpdate.call(this);
				if (ch) {
					this._mvDir = ch._direction;
					this._mvPat = ch._pattern;
				}
			};
		}
	});

	MV.patch({
		id: 'render.tilemap-sort',
		phase: 'onload',
		configFlag: 'cullSprites',
		kind: 'approximation',
		patches: ['Tilemap.prototype._sortChildren', 'Tilemap.prototype._compareChildOrder']
	}, function () {
		// Throttle Tilemap._sortChildren to every 8th frame (sorting 150-328 sprites in JS is expensive)
		if (typeof global.Tilemap === 'function' && global.Tilemap.prototype._sortChildren) {
			var _origSortChildren = global.Tilemap.prototype._sortChildren;
			global.Tilemap.prototype._sortChildren = function() {
				this._vitaSortTick = (this._vitaSortTick || 0) + 1;
				if ((this._vitaSortTick & 7) === 1) {
					_origSortChildren.call(this);
				}
			};
		}
		// A comparator that cannot be inconsistent. Vanilla compares `a.z - b.z`, and
		// Sprite_Character only assigns z in updatePosition (initMembers leaves it undefined),
		// so any sprite that reaches a sort before its first full update yields NaN. Array
		// sort with an inconsistent comparator may return an arbitrary order, which moves the
		// z=0/z=4 tile layers relative to the character sprites and reads on screen as missing
		// tiles and missing enemies. Coercing the three keys to finite numbers keeps the
		// ordering a total order no matter what state a child is in.
		if (typeof global.Tilemap === 'function' && global.Tilemap.prototype._compareChildOrder) {
			global.Tilemap.prototype._compareChildOrder = function(a, b) {
				var az = +a.z || 0, bz = +b.z || 0;
				if (az !== bz) return az - bz;
				var ay = +(a.position ? a.position.y : a.y) || 0;
				var by = +(b.position ? b.position.y : b.y) || 0;
				if (ay !== by) return ay - by;
				return (+a.spriteId || 0) - (+b.spriteId || 0);
			};
		}
	});

	MV.patch({
		id: 'render.tilemap',
		phase: 'onload',
		kind: 'transparent',
		patches: [
			'Tilemap.prototype._createLayers',
			'Tilemap.prototype.setData',
			'Tilemap.prototype.update',
			'Tilemap.prototype.updateTransform',
			'Tilemap.prototype._paintAllTiles',
			'Tilemap.prototype._updateLayerPositions'
		]
	}, function () {
		// Direct GPU Tilemap (eliminates 912x720 software canvases, JS blits, and 5.2 MB VRAM uploads)
		if (typeof global.Tilemap === 'function') {
			global.Tilemap.prototype._createLayers = function() {
				this._lowerLayer = new PIXI.Container();
				this._lowerLayer.z = 0;
				this._lowerLayer._gpuTileLayer = 0;
				this._lowerLayer._tilemap = this;
				this._upperLayer = new PIXI.Container();
				this._upperLayer.z = 4;
				this._upperLayer._gpuTileLayer = 1;
				this._upperLayer._tilemap = this;
				this.addChild(this._lowerLayer);
				this.addChild(this._upperLayer);
			};
			var _origSetData = global.Tilemap.prototype.setData;
			global.Tilemap.prototype.setData = function(width, height, data) {
				_origSetData.call(this, width, height, data);
				if (data) __native.tilemapSetData(width, height, data);
				if (this.flags) {
					this._gpuFlagsRef = this.flags;
					__native.tilemapSetFlags(this.flags);
				}
			};
			var MVGraphics = global.Graphics;
			var _hasFc = !!(MVGraphics && typeof MVGraphics.frameCount === 'number');
			global.Tilemap.prototype.update = function() {
				this.animationCount++;
				this.animationFrame = Math.floor(this.animationCount / 30);
				var ch = this.children;
				var fc = _hasFc ? MVGraphics.frameCount : 0;
				for (var i = 0, len = ch.length; i < len; i++) {
					var c = ch[i];
					if (!c) continue;
					// Skip off-screen Sprite_Characters at the loop level (avoids ~100+ JS calls/f).
					if (c._mvOffScreen && _hasFc && c._character &&
						((c._character._eventId + fc) & 3) !== 0) {
						continue;
					}
					if (c.update) c.update();
				}
				if ((this.animationCount & 63) === 0 && this.bitmaps) {
					for (var b = 0, blen = this.bitmaps.length; b < blen; b++) {
						if (this.bitmaps[b]) this.bitmaps[b].touch();
					}
				}
			};
			global.Tilemap.prototype.updateTransform = function() {
				this.animationFrame = Math.floor(this.animationCount / 30);
				this._sortChildren();
				PIXI.Container.prototype.updateTransform.call(this);
			};
			global.Tilemap.prototype._paintAllTiles = function() {};
			global.Tilemap.prototype._updateLayerPositions = function() {};
		}
	});

	MV.patch({
		id: 'render.sprite-tint',
		phase: 'onload',
		kind: 'approximation',
		patches: ['Sprite.prototype._needsTint']
	}, function () {
		// Native GPU Sprite blendColor/colorTone (replaces slow software _executeTint & _tinter Canvas2D
		// allocations in Scene_Battle; fixes white-rectangle limb flash and saves battle RAM/VRAM!)
		if (typeof global.Sprite === 'function' && global.Sprite.prototype._needsTint) {
			global.Sprite.prototype._needsTint = function() { return false; };
		}
	});

	MV.patch({
		id: 'render.scroll-text',
		phase: 'onload',
		requires: ['Window_ScrollText'],
		configFlag: 'scrollTextPaging',
		kind: 'approximation',
		patches: [
			'Window_ScrollText.prototype.refresh',
			'Window_ScrollText.prototype.contentsHeight',
			'Window_ScrollText.prototype.updateMessage'
		]
	}, function () {
		// Show Scrolling Text draws the whole text into one contents bitmap; the 141-line
		// credits needs 780x5076, over the 4096 texture limit, so nothing was drawn at all.
		// Past MAX_H, keep a window-sized bitmap and redraw the visible lines while scrolling.
		// Lines are then drawn individually, so an escape code left open across a line break
		// loses its state.
		var W = global.Window_ScrollText.prototype;
		var MAX_H = 2048;
		var _origRefresh = W.refresh;

		W.refresh = function() {
			var ts = { index: 0 };
			ts.text = this.convertEscapeCharacters(this._text);
			this.resetFontSettings();
			this._allTextHeight = this.calcTextHeight(ts, true);
			this._mvPaged = this._allTextHeight > MAX_H;
			if (!this._mvPaged) {
				_origRefresh.call(this);
				return;
			}
			this._mvLines = this._text.split('\n');
			this._mvScrollY = -this.height;
			this.createContents();
			this.origin.y = 0;
			this._mvFill();
		};

		// As many whole lines as MAX_H allows. Scrolling within a page is just origin.y, which
		// touches no pixels, so the page is refilled only when the view reaches its end.
		W._mvSlotCount = function() {
			return Math.max(Math.ceil(this.height / this.lineHeight()) + 1,
				Math.floor((MAX_H - 1) / this.lineHeight()));
		};

		W.contentsHeight = function() {
			if (this._mvPaged) return this._mvSlotCount() * this.lineHeight() + 1;
			return Math.max(this._allTextHeight, 1);
		};

		// Slot k holds line _mvBase + k at y = 1 + k*lineHeight.
		W._mvDrawSlot = function(k) {
			var i = this._mvBase + k;
			if (i < 0 || i >= this._mvLines.length) return;
			this.drawTextEx(this._mvLines[i], this.textPadding(), 1 + k * this.lineHeight());
		};

		W._mvFill = function() {
			var lh = this.lineHeight();
			this._mvBase = Math.floor(this._mvScrollY / lh);
			this._mvSlots = this._mvSlotCount();
			this.contents.clear();
			for (var k = 0; k < this._mvSlots; k++) this._mvDrawSlot(k);
		};

		W.updateMessage = function() {
			if (!this._mvPaged) {
				this.origin.y += this.scrollSpeed();
				if (this.origin.y >= this.contents.height) this.terminateMessage();
				return;
			}
			this._mvScrollY += this.scrollSpeed();
			if (this._mvScrollY >= this._allTextHeight) {
				this.terminateMessage();
				return;
			}
			// Pure origin.y scroll until the view runs off the rendered page.
			var off = this._mvScrollY - this._mvBase * this.lineHeight();
			var visible = this.height - this.padding * 2;
			if (off < 0 || off + visible > this.contents.height) {
				this._mvFill();
				off = this._mvScrollY - this._mvBase * this.lineHeight();
			}
			this.origin.y = off;
		};
	});

	MV.patch({
		id: 'render.screen-tone',
		phase: 'onload',
		requires: ['Spriteset_Base', 'ScreenSprite', 'Game_Screen'],
		configFlag: 'screenTone',
		kind: 'approximation',
		patches: [
			'Spriteset_Base.prototype.createToneChanger',
			'Spriteset_Base.prototype.updateToneChanger'
		]
	}, function () {
		// ToneSprite needs 'saturation'/'lighter'/'difference' composite ops the native
		// renderer lacks, so command 223 drew nothing. Approximated with a ScreenSprite:
		// alpha blend, so no per-channel add/subtract and no tone[3] desaturation.
		var SB = global.Spriteset_Base.prototype;

		// Child order matches vanilla ToneSprite, so pictures and weather stay untinted.
		SB.createToneChanger = function() {
			this._mvToneSprite = new global.ScreenSprite();
			this._mvToneSprite.opacity = 0;
			this.addChild(this._mvToneSprite);
		};

		SB.updateToneChanger = function() {
			var tone = global.$gameScreen.tone();
			var cur = this._tone;
			if (cur && cur[0] === tone[0] && cur[1] === tone[1] &&
				cur[2] === tone[2] && cur[3] === tone[3]) return;
			this._tone = tone.slice();
			var s = this._mvToneSprite;
			if (!s) return;
			var r = tone[0], g = tone[1], b = tone[2];
			var neg = Math.max(0, -r, -g, -b);
			var pos = Math.max(0, r, g, b);
			if (neg >= pos && neg > 0) {
				s.setColor(0, 0, 0);
				s.opacity = neg;
			} else if (pos > 0) {
				// Dominant channel to 255; opacity carries strength.
				var k = 255 / pos;
				s.setColor(Math.round(Math.max(0, r) * k),
					Math.round(Math.max(0, g) * k),
					Math.round(Math.max(0, b) * k));
				s.opacity = pos;
			} else {
				s.opacity = 0;
			}
		};
	});

	MV.patch({
		id: 'render.defer-image-swap',
		phase: 'onload',
		requires: ['Sprite'],
		configFlag: 'deferImageSwap',
		kind: 'approximation',
		patches: [
			'Sprite.prototype.bitmap',
			'Sprite_Character.prototype.updateBitmap'
		]
	}, function () {
		// A sprite assigned a still-decoding bitmap draws nothing, so a 322 image swap blanks
		// the character for a few frames. Hold the old bitmap until the new one is ready.
		var SWAP_WAIT_LIMIT = 120;   // frames before giving up and showing whatever we have

		// Defers the whole commit, not just the bitmap: the old sheet with a new
		// _characterIndex would sample the wrong cell. Hence _mvOwnDefer below.
		if (typeof global.Sprite_Character === 'function') {
			global.Sprite_Character.prototype._mvOwnDefer = true;
			global.Sprite_Character.prototype.updateBitmap = function() {
				if (!this.isImageChanged()) return;
				var tileId = this._character.tileId();
				var cur = this._bitmap;
				if (tileId <= 0 && cur && cur.isReady()) {
					var next = global.ImageManager.loadCharacter(this._character.characterName());
					if (next && !next.isReady() && !next.isError()) {
						this._mvSwapWait = (this._mvSwapWait || 0) + 1;
						if (this._mvSwapWait < SWAP_WAIT_LIMIT) return;
					}
				}
				this._mvSwapWait = 0;
				this._tilesetId = global.$gameMap.tilesetId();
				this._tileId = tileId;
				this._characterName = this._character.characterName();
				this._characterIndex = this._character.characterIndex();
				if (this._tileId > 0) this.setTileBitmap();
				else this.setCharacterBitmap();
			};
		}

		// Battler/enemy/picture swaps are caught in the setter, not their updateBitmap:
		// YEP_BattleEngineCore captured vanilla Sprite_Actor.updateBitmap by reference.
		var desc = Object.getOwnPropertyDescriptor(global.Sprite.prototype, 'bitmap');
		if (desc && typeof desc.get === 'function' && typeof desc.set === 'function') {
			var _origGet = desc.get, _origSet = desc.set;
			Object.defineProperty(global.Sprite.prototype, 'bitmap', {
				get: _origGet,
				set: function(value) {
					if (this._bitmap === value) return;
					var cur = this._bitmap;
					// null/error/first-load commit immediately: clearing a sprite must still clear.
					if (!this._mvOwnDefer &&
						value && cur && cur.isReady() && !value.isReady() && !value.isError()) {
						var self = this;
						this._mvPendingBitmap = value;
						value.addLoadListener(function() {
							if (self._mvPendingBitmap !== value) return;
							self._mvPendingBitmap = null;
							_origSet.call(self, value);
						});
						return;
					}
					this._mvPendingBitmap = null;
					_origSet.call(this, value);
				},
				configurable: true
			});
		}
	});

	MV.patch({
		id: 'render.encounter-effect',
		phase: 'onload',
		kind: 'approximation',
		patches: ['Scene_Map.prototype.updateEncounterEffect']
	}, function () {
		// Keep the encounter white flash, battle BGM, and fade-out, but skip $gameScreen.setZoom()
		// (GPU tilemap renders at 1x scale, so vanilla zoom shifts sprites unevenly like a shake).
		if (typeof global.Scene_Map === 'function' && global.Scene_Map.prototype.updateEncounterEffect) {
			global.Scene_Map.prototype.updateEncounterEffect = function() {
				if (this._encounterEffectDuration > 0) {
					this._encounterEffectDuration--;
					var speed = this.encounterEffectSpeed();
					var n = speed - this._encounterEffectDuration;
					if (n === 2) {
						this.snapForBattleBackground();
						this.startFlashForEncounter(speed / 2);
					}
					if (n === Math.floor(speed / 6)) {
						this.startFlashForEncounter(speed / 2);
					}
					if (n === Math.floor(speed / 2)) {
						BattleManager.playBattleBgm();
						this.startFadeOut(this.fadeSpeed());
					}
				}
			};
		}
	});
