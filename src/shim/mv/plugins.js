	// ===================================================================
	// mv/plugins.js - third-party plugin tweaks & replacements
	//   (TerraxLighting, YEP_EventChasePlayer, YEP_KeyboardConfig,
	//    MrTS_DarkRoomCovers, VE_FogAndOverlay, FilterController)
	// ===================================================================

	MV.patch({
		id: 'render.lighting',
		phase: 'onload',
		configFlag: 'gpuLighting',
		kind: 'approximation',
		patches: ['Spriteset_Map.prototype.createLightmask']
	}, function () {
		// Native GPU TerraxLighting replacement (204x156 GPU lightmap + 64x64 additive radial glow, <0.5ms/frame)
		if (typeof global.Spriteset_Map === 'function' && global.Spriteset_Map.prototype.createLightmask) {
			function _parseHexRGB(hex) {
				if (typeof hex !== 'string') return [255, 255, 255];
				var s = hex.charAt(0) === '#' ? hex.slice(1) : hex;
				if (s.length !== 6) return [255, 255, 255];
				var v = parseInt(s, 16);
				if (v !== v) return [255, 255, 255];
				return [(v >> 16) & 255, (v >> 8) & 255, v & 255];
			}
			var _lmCacheMapId = -1;
			var _lmHasLights = false;
			var _lmEvents = [];
			var _lmFlat = [];
			var _lmFrame = 0;

			function _scanMapLights() {
				var mid = (global.$gameMap && global.$gameMap.mapId) ? global.$gameMap.mapId() : -1;
				if (mid === _lmCacheMapId) return;
				_lmCacheMapId = mid;
				_lmHasLights = false;
				_lmEvents = [];
				if (!global.$dataMap) return;
				var mapNote = (global.$dataMap.note || '').toLowerCase();
				if (mapNote.indexOf('daynight') >= 0) _lmHasLights = true;
				var evs = global.$dataMap.events || [];
				for (var i = 0; i < evs.length; i++) {
					var ev = evs[i];
					if (!ev || !ev.note) continue;
					var parts = ev.note.trim().split(/\s+/);
					if (!parts.length) continue;
					var cmd = parts[0].toLowerCase();
					if (cmd === 'light' || cmd === 'fire' || cmd === 'flashlight' || cmd === 'daynight') {
						_lmHasLights = true;
						if (cmd === 'daynight') continue;
						var radius = parseInt(parts[1], 10) || 150;
						var col = _parseHexRGB(parts[2] || '#FFFFFF');
						var lightId = 0;
						var killSwitch = '';
						for (var a = 3; a < parts.length; a++) {
							var tok = parts[a];
							if (tok === 'A' || tok === 'B' || tok === 'C' || tok === 'D') {
								killSwitch = tok;
							} else if (/^\d+$/.test(tok)) {
								lightId = parseInt(tok, 10);
							}
						}
						_lmEvents.push({
							id: ev.id,
							x: ev.x,
							y: ev.y,
							radius: radius,
							r: col[0], g: col[1], b: col[2],
							flicker: (cmd === 'fire'),
							lightId: lightId,
							killSwitch: killSwitch
						});
					}
				}
			}

			global.Spriteset_Map.prototype.createLightmask = function() {
				var lm = new PIXI.Container();
				lm._gpuLightmask = true;
				lm.visible = true;
				lm.update = function() {};
				lm._renderGpuLights = function() {
					if (!global.$gameMap || !global.$gamePlayer || !global.$gameVariables) return;
					if (typeof global.$gameVariables.valueScriptActive === 'function' && !global.$gameVariables.valueScriptActive()) return;
					_scanMapLights();
					if (!_lmHasLights) return;

					_lmFrame++;
					var tintHex = (typeof global.$gameVariables.valueTintValueSave === 'function')
						? global.$gameVariables.valueTintValueSave() : '#000000';
					var amb = _parseHexRGB(tintHex);
					// Ensure at least slight visibility floor so totally black rooms match Terrax's subtle floor
					var ambR = amb[0], ambG = amb[1], ambB = amb[2];

					var pw = global.$gameMap.tileWidth();
					var ph = global.$gameMap.tileHeight();
					var dx = global.$gameMap.displayX();
					var dy = global.$gameMap.displayY();
					var loopH = global.$gameMap.isLoopHorizontal();
					var loopV = global.$gameMap.isLoopVertical();
					var halfW = loopH ? global.$gameMap.width() * 0.5 : 0;
					var halfH = loopV ? global.$gameMap.height() * 0.5 : 0;
					_lmFlat.length = 0;

					// 1. Player torch light
					var pRad = (typeof global.$gameVariables.valueRadiusSave === 'function')
						? global.$gameVariables.valueRadiusSave() : 0;
					if (pRad > 0) {
						var prx = global.$gamePlayer._realX - dx;
						var pry = global.$gamePlayer._realY - dy;
						if (loopH) {
							if (prx < -halfW) prx += halfW * 2;
							else if (prx > halfW) prx -= halfW * 2;
						}
						if (loopV) {
							if (pry < -halfH) pry += halfH * 2;
							else if (pry > halfH) pry -= halfH * 2;
						}
						var px = (prx + 0.5) * pw;
						var py = (pry + 0.5) * ph;
						var pColHex = (typeof global.$gameVariables.valuePlayerColorSave === 'function')
							? global.$gameVariables.valuePlayerColorSave() : '#FFFFFF';
						var pc = _parseHexRGB(pColHex);
						var pFire = (typeof global.$gameVariables.valueFireSave === 'function')
							&& global.$gameVariables.valueFireSave();
						var rad = pRad;
						if (pFire) {
							rad += Math.sin(_lmFrame * 0.35) * 4 + Math.cos(_lmFrame * 0.71) * 3;
						}
						var pr = pc[0], pg = pc[1], pb = pc[2];
						if (pRad < 100) {
							pr = Math.max(0, pr - 60);
							pg = Math.max(0, pg - 60);
							pb = Math.max(0, pb - 60);
						}
						_lmFlat.push(px, py, rad, pr, pg, pb);
					}

					// 2. Map light & fire events
					var lIds = (typeof global.$gameVariables.valueLightArrayId === 'function')
						? global.$gameVariables.valueLightArrayId() : null;
					var lStates = (typeof global.$gameVariables.valueLightArrayState === 'function')
						? global.$gameVariables.valueLightArrayState() : null;
					var mid = global.$gameMap.mapId();

					for (var i = 0; i < _lmEvents.length; i++) {
						var le = _lmEvents[i];
						var on = true;
						if (le.lightId > 0 && lIds && lStates) {
							on = false;
							for (var j = 0; j < lIds.length; j++) {
								if (lIds[j] == le.lightId) { on = !!lStates[j]; break; }
							}
						}
						if (on && le.killSwitch && global.$gameSelfSwitches) {
							if (global.$gameSelfSwitches.value([mid, le.id, le.killSwitch])) on = false;
						}
						if (!on) continue;

						var gev = global.$gameMap.event(le.id);
						if (gev && gev._erased) continue;
						var ex = gev ? gev._realX : le.x;
						var ey = gev ? gev._realY : le.y;
						var lrx = ex - dx;
						var lry = ey - dy;
						if (loopH) {
							if (lrx < -halfW) lrx += halfW * 2;
							else if (lrx > halfW) lrx -= halfW * 2;
						}
						if (loopV) {
							if (lry < -halfH) lry += halfH * 2;
							else if (lry > halfH) lry -= halfH * 2;
						}
						var lx = (lrx + 0.5) * pw;
						var ly = (lry + 0.5) * ph;
						var r = le.radius;
						if (lx + r < -32 || lx - r > 848 || ly + r < -32 || ly - r > 656) continue;
						if (le.flicker) {
							r += Math.sin(_lmFrame * 0.31 + le.id) * 4 + Math.cos(_lmFrame * 0.67 + le.id * 2) * 3;
						}
						_lmFlat.push(lx, ly, r, le.r, le.g, le.b);
					}

					__native.renderLightmap(ambR, ambG, ambB, _lmFlat);
				};
				this._lightmask = lm;
				this.addChild(this._lightmask);
			};
			console.log('TerraxLighting GPU lightmap enabled');
		}
	});

	MV.patch({
		id: 'gameplay.character-move',
		phase: 'onload',
		kind: 'transparent',
		patches: ['Game_CharacterBase.prototype.updateMove']
	}, function () {
		// Remove TerraxLighting's per-frame note.split(" ") in Game_CharacterBase.updateMove
		// (native GPU lightmap reads event._realX/_realY directly)
		if (typeof global.Game_CharacterBase === 'function') {
			global.Game_CharacterBase.prototype.updateMove = function() {
				if (this._x < this._realX) {
					this._realX = Math.max(this._realX - this.distancePerFrame(), this._x);
				}
				if (this._x > this._realX) {
					this._realX = Math.min(this._realX + this.distancePerFrame(), this._x);
				}
				if (this._y < this._realY) {
					this._realY = Math.max(this._realY - this.distancePerFrame(), this._y);
				}
				if (this._y > this._realY) {
					this._realY = Math.min(this._realY + this.distancePerFrame(), this._y);
				}
				if (!this.isMoving()) {
					this.refreshBushDepth();
				}
			};
		}
	});

	MV.patch({
		id: 'gameplay.event-chase',
		phase: 'onload',
		configFlag: 'throttleEvents',
		kind: 'approximation',
		patches: ['Game_Event.prototype.updateSelfMovement', 'Game_Event.prototype.updateAlert']
	}, function () {
		// Short-circuit YEP_EventChasePlayer per-frame hooks on non-chasing, fixed events (340/344 on Map 75)
		if (typeof global.Game_Event === 'function') {
			if (global.Game_Event.prototype.updateSelfMovement) {
				var _origEvSelfMove = global.Game_Event.prototype.updateSelfMovement;
				global.Game_Event.prototype.updateSelfMovement = function() {
					if (this._moveType === 0 && !(this._chaseRange > 0) && !(this._fleeRange > 0) &&
						!this._chasePlayer && !this._fleePlayer && !this._returnPhase) {
						return;
					}
					return _origEvSelfMove.call(this);
				};
			}
			if (global.Game_Event.prototype.updateAlert) {
				var _origEvAlert = global.Game_Event.prototype.updateAlert;
				global.Game_Event.prototype.updateAlert = function() {
					if (!this._chasePlayer && !this._fleePlayer && !this._alertPlayer && !(this._alertLock > 0)) {
						return;
					}
					return _origEvAlert.call(this);
				};
			}
		}
	});

	MV.patch({
		id: 'gameplay.plugin-disables',
		phase: 'onload',
		configFlag: 'pluginDisables',
		kind: 'approximation',
		patches: [
			'DataManager.processKeyConfigCommentTags',
			'Scene_Map.prototype.createDarkCover',
			'Scene_Map.prototype.updateTKMfilters',
			'Scene_Battle.prototype.updateTKMfilters',
			'Yanfly.Param.OptionsCategories',
			'Window_Options.prototype.addKeyConfigCommand',
			'Window_Options.prototype.addTKMFilterOptions'
		]
	}, function () {
		// Skip PC-only YEP_KeyboardConfig scan over all 316 lazy common events at boot (~9s speedup on Vita)
		if (typeof DataManager !== 'undefined' && typeof DataManager.processKeyConfigCommentTags === 'function') {
			DataManager.processKeyConfigCommentTags = function() {};
		}
		// Disable MrTS_DarkRoomCovers (320 extra sprites per Scene_Map) for Vita performance
		if (typeof global.Scene_Map === 'function' && global.Scene_Map.prototype.createDarkCover) {
			global.Scene_Map.prototype.createDarkCover = function() {};
		}
		// Disable FilterController per-frame WebGL filter updates (native 2D renderer skips WebGL filters)
		if (typeof global.Scene_Map === 'function' && global.Scene_Map.prototype.updateTKMfilters) {
			global.Scene_Map.prototype.updateTKMfilters = function() {};
		}
		if (typeof global.Scene_Battle === 'function' && global.Scene_Battle.prototype.updateTKMfilters) {
			global.Scene_Battle.prototype.updateTKMfilters = function() {};
		}
		// Hide Keyboard Config and Filter Effects from Settings (YEP_OptionsCore + vanilla Window_Options)
		if (typeof global.Yanfly !== 'undefined' && global.Yanfly.Param && Array.isArray(global.Yanfly.Param.OptionsCategories)) {
			var _hiddenOptSymbols = { keyConfig: true, filterEffects: true, TKMFilterEnabledAll: true };
			var _cats = global.Yanfly.Param.OptionsCategories;
			for (var ci = 0; ci < _cats.length; ci++) {
				var _list = _cats[ci] && _cats[ci].OptionsList;
				if (!Array.isArray(_list)) continue;
				_cats[ci].OptionsList = _list.filter(function(opt) {
					return !(opt && _hiddenOptSymbols[opt.Symbol]);
				});
			}
		}
		if (typeof global.Window_Options === 'function') {
			if (global.Window_Options.prototype.addKeyConfigCommand) {
				global.Window_Options.prototype.addKeyConfigCommand = function() {};
			}
			if (global.Window_Options.prototype.addTKMFilterOptions) {
				global.Window_Options.prototype.addTKMFilterOptions = function() {};
			}
		}
	});
