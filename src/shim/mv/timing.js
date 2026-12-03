	// ===================================================================
	// mv/timing.js - delta-time movement, animation, and UI speed scaling
	// ===================================================================

	MV.patch({
		id: 'gameplay.speed-scale',
		phase: 'onload',
		requires: ['SceneManager'],
		kind: 'approximation',
		patches: [
			'Scene_Base.prototype.fadeSpeed',
			'SceneManager.updateMain',
			'Game_CharacterBase.prototype.distancePerFrame',
			'Game_CharacterBase.prototype.animationWait'
		]
	}, function () {
			if (typeof global.Scene_Base === 'function') {
				// Snappier screen fades (~0.35s total instead of ~1.6s at 30 FPS)
				global.Scene_Base.prototype.fadeSpeed = function() {
					return Math.max(6, Math.round(12 / (global._vitaSpeedScale || 1.0)));
				};
			}
			// 1 logic step per rendered frame + smooth real-time movement speed compensation + profiler.
			// The update/render split has to be timed inline (a wrapper only sees the
			// whole call), so it is gated on MV.config.profile. t0 is always needed:
			// the speed scale is derived from it.
			var _perfFrames = 0, _perfUpdMs = 0, _perfRenMs = 0, _perfUpdMax = 0;
			var _lastFrameMs = __native.now();
			var PROF = !!MV.config.profile;
			// GC attribution. collections/60f alone does not say what GC costs, and a mean
			// update time alone cannot tell a flat per-write tax (write barriers) from
			// periodic pauses. The pair does: pauses show up as updMax >> update.
			var _gcAvail = PROF && typeof __native.gcInfo === 'function';
			var _gcPrevCollections = _gcAvail ? __native.gcInfo().collections : 0;
			global._vitaSpeedScale = 1.0;
			SceneManager.updateMain = function() {
				var t0 = __native.now();
				var dtMs = t0 - _lastFrameMs;
				_lastFrameMs = t0;
				if (dtMs > 0 && dtMs < 100) {
					var targetScale = dtMs / (1000.0 / 60.0);
					if (targetScale < 1.0) targetScale = 1.0;
					if (targetScale > 2.2) targetScale = 2.2;
					global._vitaSpeedScale = global._vitaSpeedScale * 0.8 + targetScale * 0.2;
				}
				this.updateInputData();
				this.changeScene();
				this.updateScene();
				if (!PROF) {
					this.renderScene();
					this.requestUpdate();
					return;
				}
				var t1 = __native.now();
				this.renderScene();
				var t2 = __native.now();
				var updMs = t1 - t0;
				_perfUpdMs += updMs;
				if (updMs > _perfUpdMax) _perfUpdMax = updMs;
				_perfRenMs += (t2 - t1);
				_perfFrames++;
				if (_perfFrames >= 60) {
					var sname = (this._scene && this._scene.constructor) ? this._scene.constructor.name : '?';
					var waitInfo = '';
					if (!this._sceneStarted && this._scene && typeof ImageManager !== 'undefined' && ImageManager._imageCache) {
						var pending = [];
						var items = ImageManager._imageCache._items || {};
						for (var ik in items) {
							var ib = items[ik] && items[ik].bitmap;
							if (ib && !ib.isRequestOnly() && !ib.isReady()) {
								pending.push(ik + '(' + ib._loadingState + ')');
							}
						}
						waitInfo = ' [WAITING: started=' + !!this._sceneStarted + ' mapLoaded=' + !!(this._scene._mapLoaded) + ' pendingImgs=' + pending.slice(0, 5).join(',') + ']';
					}
					var gcInfoStr = '';
					if (_gcAvail) {
						var gi = __native.gcInfo();
						gcInfoStr = ' gc=' + (gi.collections - _gcPrevCollections) + '/60f' +
							' heap=' + gi.heapMB.toFixed(1) + 'MB' +
							' live=' + gi.allocMB.toFixed(1) + 'MB';
						_gcPrevCollections = gi.collections;
					}
					console.log('Perf (' + sname + '): update=' + (_perfUpdMs / _perfFrames).toFixed(1) +
						'ms(max ' + _perfUpdMax.toFixed(1) + 'ms) render=' + (_perfRenMs / _perfFrames).toFixed(1) +
						'ms' + gcInfoStr + waitInfo);
					_perfFrames = 0; _perfUpdMs = 0; _perfRenMs = 0; _perfUpdMax = 0;
				}
				this.requestUpdate();
			};
			// Keep walking/running/enemy speed at 1.0x real-time even at 30-45 FPS (zero extra CPU cost)
			if (typeof global.Game_CharacterBase === 'function') {
				var _origDistPerFrame = global.Game_CharacterBase.prototype.distancePerFrame;
				global.Game_CharacterBase.prototype.distancePerFrame = function() {
					return _origDistPerFrame.call(this) * (global._vitaSpeedScale || 1.0);
				};
				var _origAnimWait = global.Game_CharacterBase.prototype.animationWait;
				global.Game_CharacterBase.prototype.animationWait = function() {
					return Math.max(1, Math.round(_origAnimWait.call(this) / (global._vitaSpeedScale || 1.0)));
				};
			}
	});

	MV.patch({
		id: 'gameplay.ui-speed-scale',
		phase: 'onload',
		requires: ['Window', 'Window_Base'],
		kind: 'approximation',
		patches: [
			'Window.prototype.update',
			'Window_Base.prototype.updateOpen',
			'Window_Base.prototype.updateClose',
			'Window_Message.prototype.updateMessage',
			'Window_Message.prototype.updateWait',
			'Window_ScrollText.prototype.scrollSpeed',
			'Sprite_Balloon.prototype.update',
			'Sprite_Animation.prototype.setupRate',
			'Sprite_Damage.prototype.update',
			'Window_BattleLog.prototype.updateWaitCount',
			'Sprite_Battler.prototype.startMove',
			'Sprite_Actor.prototype.motionSpeed',
			'Sprite_StateIcon.prototype.animationWait',
			'Sprite_StateOverlay.prototype.animationWait',
			'Sprite_Weapon.prototype.animationWait',
			'Sprite_Enemy.prototype.updateEffect'
		]
	}, function () {
		// MV times window open/close, message typing and balloons in *frames*, so a 30 FPS
		// cap doubles all of them in wall-clock terms: a window takes 8 frames to open
		// either way, 133 ms at 60 FPS and 267 ms at 30.
		//
		// Keyed off the same smoothed delta movement uses (_vitaSpeedScale) rather than off
		// MV.config.frameCap, for two reasons: a map running *below* its cap gets sped up by
		// what it actually lost rather than by what it was supposed to hit, and with
		// frameCap = 0 the scale settles at 1.0 so every call below is a no-op -- the patch
		// costs nothing when frames are already on time, and still compensates a heavy map
		// that drops to 32 FPS on its own.
		//
		// Only *self-contained* animations are scaled: each finishes on its own terms and
		// the interpreter waits on that animation's own state (isOpen, isBalloonPlaying,
		// the message window's). Deliberately NOT scaled are Game_Screen fades/tone/
		// shake/zoom, Game_Picture moves and the Wait command -- those are author-timed in
		// frames and routinely run *alongside* a fixed Wait, so scaling one side and not
		// the other would desync scripted sequences.
		function _scale() {
			var s = global._vitaSpeedScale || 1.0;
			return s > 1.0 ? s : 1.0;
		}

		// Cursor blink and the message pause sign both derive from _animationCount, which
		// is only ever read as '% 40' or 'Math.floor(/16)', so a fractional value is fine.
		// Scale whatever the original added rather than assuming it added exactly 1, so a
		// plugin that changes the step keeps working.
		var _origWindowUpdate = global.Window.prototype.update;
		global.Window.prototype.update = function() {
			var before = this._animationCount;
			_origWindowUpdate.call(this);
			var step = this._animationCount - before;
			if (step > 0) {
				this._animationCount = before + step * _scale();
			}
		};

		// The openness setter clamps to 0..255, so an overshooting step cannot escape the
		// range and isOpen()/isClosed() still land exactly.
		global.Window_Base.prototype.updateOpen = function() {
			if (this._opening) {
				this.openness += 32 * _scale();
				if (this.isOpen()) {
					this._opening = false;
				}
			}
		};
		global.Window_Base.prototype.updateClose = function() {
			if (this._closing) {
				this.openness -= 32 * _scale();
				if (this.isClosed()) {
					this._closing = false;
				}
			}
		};

		if (typeof global.Window_Message === 'function') {
			// Vanilla types one character per frame, so at 30 FPS text crawls. Run the
			// original repeatedly rather than reimplementing its loop: that keeps
			// YEP_MessageCore's word-wrap hooks inside processCharacter intact, and the
			// original already breaks on pause/_waitCount and nulls _textState at the end,
			// so the extra calls are self-limiting. The fractional remainder is carried on
			// the window (never serialized -- only $game* objects go into saves) so a
			// scale of 1.5 averages three characters every two frames instead of rounding
			// up to two every frame.
			var _origUpdateMessage = global.Window_Message.prototype.updateMessage;
			global.Window_Message.prototype.updateMessage = function() {
				var first = _origUpdateMessage.call(this);
				if (!first) return first;
				var credit = (this._mvCharCredit || 0) + _scale() - 1;
				while (credit >= 1) {
					credit -= 1;
					// Same stop conditions the original uses for its own fast-forward loop.
					if (!this._textState || this.pause || this._waitCount > 0) {
						credit = 0;
						break;
					}
					if (!_origUpdateMessage.call(this)) break;
				}
				this._mvCharCredit = credit;
				return first;
			};

			// '\.' and '\|' waits inside a message are part of how fast the message reads,
			// so they scale with it. Window_BattleLog has its own updateWait and is left
			// alone (battle is uncapped).
			global.Window_Message.prototype.updateWait = function() {
				if (this._waitCount > 0) {
					this._waitCount -= _scale();
					if (this._waitCount < 0) this._waitCount = 0;
					return true;
				}
				return false;
			};
		}

		// Show Scrolling Text. Scaling scrollSpeed() rather than updateMessage() leaves
		// the terminate-at-bottom check reading the real position.
		if (typeof global.Window_ScrollText === 'function') {
			var _origScrollSpeed = global.Window_ScrollText.prototype.scrollSpeed;
			global.Window_ScrollText.prototype.scrollSpeed = function() {
				return _origScrollSpeed.call(this) * _scale();
			};
		}

		// Emotion balloons over map events. frameIndex() derives from _duration through
		// Math.floor, and isPlaying() is '_duration > 0', so a fractional countdown is safe.
		if (typeof global.Sprite_Balloon === 'function' && typeof global.Sprite_Base === 'function') {
			global.Sprite_Balloon.prototype.update = function() {
				global.Sprite_Base.prototype.update.call(this);
				if (this._duration > 0) {
					this._duration -= _scale();
					if (this._duration < 0) this._duration = 0;
					if (this._duration > 0) {
						this.updateFrame();
					}
				}
			};
		}

		// Battle animations -- which also play on the map via requestAnimation, so these
		// have been running at half speed under the Scene_Map cap all along.
		//
		// Scale the *rate* rather than the countdown: updateMain advances a cell on
		// '_duration % _rate === 0' and currentFrameIndex divides by _rate, so a fractional
		// _duration would simply stop hitting the modulo and the animation would freeze on
		// one cell. _rate is the natural knob -- setupRate runs before setupDuration, which
		// derives _duration from it, and processTimingData scales flash timings by it too,
		// so everything stays coherent. Compensation is quantized to whole frames per cell
		// (scale 2.0 gives rate 2, exactly half the frames for the same wall-clock time).
		if (typeof global.Sprite_Animation === 'function') {
			global.Sprite_Animation.prototype.setupRate = function() {
				this._rate = Math.max(1, Math.round(4 / _scale()));
			};
		}

		// Damage popups: _duration is read as a plain countdown by updateChild/updateFlash/
		// updateOpacity, so scaling the step is safe.
		if (typeof global.Sprite_Damage === 'function' && typeof global.Sprite === 'function') {
			global.Sprite_Damage.prototype.update = function() {
				global.Sprite.prototype.update.call(this);
				if (this._duration > 0) {
					this._duration -= _scale();
					if (this._duration < 0) this._duration = 0;
					for (var i = 0; i < this.children.length; i++) {
						this.updateChild(this.children[i]);
					}
				}
				this.updateFlash();
				this.updateOpacity();
			};
		}

		// Counter thresholds: actor motion poses, state overlays and weapon swings all
		// advance on '++_count >= wait()'. Scale the threshold, not the counter, so those
		// comparisons stay integral.
		function _scaleWait(proto, name) {
			if (!proto || typeof proto[name] !== 'function') return;
			var orig = proto[name];
			proto[name] = function() {
				return Math.max(1, Math.round(orig.call(this) / _scale()));
			};
		}
		_scaleWait(global.Sprite_Actor && global.Sprite_Actor.prototype, 'motionSpeed');
		_scaleWait(global.Sprite_StateIcon && global.Sprite_StateIcon.prototype, 'animationWait');
		_scaleWait(global.Sprite_StateOverlay && global.Sprite_StateOverlay.prototype, 'animationWait');
		_scaleWait(global.Sprite_Weapon && global.Sprite_Weapon.prototype, 'animationWait');

		// Battler step forward/back and flinch. Scale the duration at setup rather than the
		// countdown: updateMove interpolates by the exact remaining count and finishes on
		// '_movementDuration === 0', which a fractional step would step straight over,
		// leaving the battler stuck mid-move and the action sequence waiting on it forever.
		// duration 0 means "snap there now", so it passes through untouched. Wrapped
		// outermost, over YEP_BattleEngineCore's spriteCanMove() guard.
		if (typeof global.Sprite_Battler === 'function') {
			var _origStartMove = global.Sprite_Battler.prototype.startMove;
			global.Sprite_Battler.prototype.startMove = function(x, y, duration) {
				var d = duration;
				if (d > 0) d = Math.max(1, Math.round(d / _scale()));
				_origStartMove.call(this, x, y, d);
			};
		}

		// Enemy whiten/blink/appear/disappear/collapse. The one case where neither trick
		// works: the handlers bake the duration into their visual maths (updateBlink reads
		// '_effectDuration % 10', startBossCollapse uses it directly as a frame height,
		// updateWhiten reads '16 - _effectDuration'), and the effect clears on '=== 0'. So
		// tick the whole effect extra times per frame instead, which leaves every handler's
		// arithmetic exactly as written. Extra calls are no-ops once the duration runs out.
		if (typeof global.Sprite_Enemy === 'function') {
			var _origUpdateEffect = global.Sprite_Enemy.prototype.updateEffect;
			global.Sprite_Enemy.prototype.updateEffect = function() {
				_origUpdateEffect.call(this);
				var credit = (this._mvEffectCredit || 0) + _scale() - 1;
				while (credit >= 1) {
					credit -= 1;
					if (!(this._effectDuration > 0)) {
						credit = 0;
						break;
					}
					_origUpdateEffect.call(this);
				}
				this._mvEffectCredit = credit;
			};
		}

		// Battle log pacing between action-sequence lines. Wrapped rather than replaced on
		// purpose: YEP_BattleEngineCore installs its own updateWaitCount that drops
		// vanilla's 'isFastForward() ? 3 : 1' and always steps by 1, handling fast-forward
		// through isFastForward() elsewhere instead. Scaling whatever step the installed
		// implementation actually took keeps either version (and any other plugin's) intact.
		if (typeof global.Window_BattleLog === 'function') {
			var _origUpdateWaitCount = global.Window_BattleLog.prototype.updateWaitCount;
			global.Window_BattleLog.prototype.updateWaitCount = function() {
				var before = this._waitCount;
				var r = _origUpdateWaitCount.call(this);
				var step = before - this._waitCount;
				if (step > 0) {
					this._waitCount = before - step * _scale();
					if (this._waitCount < 0) this._waitCount = 0;
				}
				return r;
			};
		}
	});
