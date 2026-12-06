	// ===================================================================
	// mv/events.js - incremental map refresh, interpreter & event pipeline
	// ===================================================================

	MV.patch({
		id: 'gameplay.map-refresh',
		phase: 'onload',
		configFlag: 'incrementalRefresh',
		kind: 'approximation',
		patches: [
			'Game_Switches.prototype.setValue',
			'Game_Variables.prototype.setValue',
			'Game_SelfSwitches.prototype.setValue',
			'Game_Map.prototype.requestRefresh',
			'Game_Map.prototype.setupEvents',
			'Game_Map.prototype.refresh'
		]
	}, function () {
		// --- Eliminate 73ms/frame Game_Map.refresh() storm on dense maps (Map001: 328 events) ---
		// 1) Skip onChange/requestRefresh when a switch/variable/self-switch is written with the SAME value.
		// 2) Track which switchIds/variableIds/self-switch events changed and only refresh dependent events!
		// 3) Lazily build the dependency index on first refresh() too so loaded saves (which skip
		//    setupEvents()) immediately benefit from incremental refresh instead of full 344-event scans.
		// NOTE: Keep dependency caches in closure vars (NOT on $gameMap) so JsonEx.stringify($gameMap)
		// never serializes them when saving (which previously caused Hermes GCBase::oom!).
		if (typeof global.Game_Switches === 'function' && typeof global.Game_Variables === 'function' && typeof global.Game_Map === 'function') {
			var _dirtySwitches = [];
			var _dirtyVars = [];
			var _dirtySelfEvents = [];
			var _forceFullRefresh = true;
			var _vitaMapRef = null;
			var _vitaMapId = 0;
			var _vitaSwDeps = null;
			var _vitaVarDeps = null;
			var _vitaCeSwDeps = null;

			function _buildDeps(map) {
				if (!map || !map._events || typeof $dataMap === 'undefined' || !$dataMap) return;
				// Build switch/variable -> event dependency maps for incremental refresh.
				// (The filtered events() list is cached by 'gameplay.events' instead.)
				var swDeps = {};
				var varDeps = {};
				var evs = map._events;
				for (var i = 0; i < evs.length; i++) {
					var ev = evs[i];
					if (!ev) continue;
					var dataEv = ev.event();
					if (dataEv && dataEv.pages) {
						for (var p = 0; p < dataEv.pages.length; p++) {
							var c = dataEv.pages[p].conditions;
							if (!c) continue;
							if (c.switch1Valid) {
								if (!swDeps[c.switch1Id]) swDeps[c.switch1Id] = [];
								if (swDeps[c.switch1Id].indexOf(ev) === -1) swDeps[c.switch1Id].push(ev);
							}
							if (c.switch2Valid) {
								if (!swDeps[c.switch2Id]) swDeps[c.switch2Id] = [];
								if (swDeps[c.switch2Id].indexOf(ev) === -1) swDeps[c.switch2Id].push(ev);
							}
							if (c.variableValid) {
								if (!varDeps[c.variableId]) varDeps[c.variableId] = [];
								if (varDeps[c.variableId].indexOf(ev) === -1) varDeps[c.variableId].push(ev);
							}
						}
					}
				}
				var ceSwDeps = {};
				var ces = map._commonEvents;
				if (ces) {
					for (var j = 0; j < ces.length; j++) {
						var ce = ces[j];
						var ceData = ce && ce.event();
						if (ceData && ceData.switchId) {
							if (!ceSwDeps[ceData.switchId]) ceSwDeps[ceData.switchId] = [];
							ceSwDeps[ceData.switchId].push(ce);
						}
					}
				}
				_vitaMapRef = map;
				_vitaMapId = map._mapId || 0;
				_vitaSwDeps = swDeps;
				_vitaVarDeps = varDeps;
				_vitaCeSwDeps = ceSwDeps;
			}

			global.Game_Switches.prototype.setValue = function(switchId, value) {
				if (switchId > 0 && switchId < $dataSystem.switches.length) {
					var b = !!value;
					if (!!this._data[switchId] === b) return;
					this._data[switchId] = b;
					_dirtySwitches.push(switchId);
					if (typeof $gameMap !== 'undefined' && $gameMap) $gameMap._needsRefresh = true;
				}
			};

			global.Game_Variables.prototype.setValue = function(variableId, value) {
				if (variableId > 0 && variableId < $dataSystem.variables.length) {
					if (typeof value === 'number') value = Math.floor(value);
					if (this._data[variableId] === value) return;
					this._data[variableId] = value;
					_dirtyVars.push(variableId);
					if (typeof $gameMap !== 'undefined' && $gameMap) $gameMap._needsRefresh = true;
				}
			};

			if (typeof global.Game_SelfSwitches === 'function') {
				global.Game_SelfSwitches.prototype.setValue = function(key, value) {
					var b = !!value;
					if (!!this._data[key] === b) return;
					if (b) {
						this._data[key] = true;
					} else {
						delete this._data[key];
					}
					if (typeof $gameMap !== 'undefined' && $gameMap) {
						if (Array.isArray(key) && key.length >= 2) {
							if (key[0] === $gameMap._mapId) {
								_dirtySelfEvents.push(key[1]);
								$gameMap._needsRefresh = true;
							}
						} else {
							_forceFullRefresh = true;
							$gameMap._needsRefresh = true;
						}
					}
				};
			}

			var _origReqRefresh = global.Game_Map.prototype.requestRefresh;
			global.Game_Map.prototype.requestRefresh = function(mapId) {
				_forceFullRefresh = true;
				return _origReqRefresh.call(this, mapId);
			};

			var _origSetupEvents = global.Game_Map.prototype.setupEvents;
			global.Game_Map.prototype.setupEvents = function() {
				_origSetupEvents.call(this);
				_forceFullRefresh = true;
				_dirtySwitches.length = 0;
				_dirtyVars.length = 0;
				_dirtySelfEvents.length = 0;
				_buildDeps(this);
			};

			var _origMapRefresh = global.Game_Map.prototype.refresh;
			global.Game_Map.prototype.refresh = function() {
				var needBuild = (this !== _vitaMapRef || this._mapId !== _vitaMapId || !_vitaSwDeps);
				if (_forceFullRefresh || needBuild) {
					if (needBuild) _buildDeps(this);
					_forceFullRefresh = false;
					_dirtySwitches.length = 0;
					_dirtyVars.length = 0;
					_dirtySelfEvents.length = 0;
					return _origMapRefresh.call(this);
				}
				var refreshedAny = false;
				for (var i = 0; i < _dirtySwitches.length; i++) {
					var sid = _dirtySwitches[i];
					var evs = _vitaSwDeps[sid];
					if (evs) {
						for (var k = 0; k < evs.length; k++) { evs[k].refresh(); refreshedAny = true; }
					}
					var ces = _vitaCeSwDeps[sid];
					if (ces) {
						for (var m = 0; m < ces.length; m++) ces[m].refresh();
					}
				}
				for (var j = 0; j < _dirtyVars.length; j++) {
					var vid = _dirtyVars[j];
					var vevs = _vitaVarDeps[vid];
					if (vevs) {
						for (var n = 0; n < vevs.length; n++) { vevs[n].refresh(); refreshedAny = true; }
					}
				}
				for (var s = 0; s < _dirtySelfEvents.length; s++) {
					var sev = this._events[_dirtySelfEvents[s]];
					if (sev) { sev.refresh(); refreshedAny = true; }
				}
				_dirtySwitches.length = 0;
				_dirtyVars.length = 0;
				_dirtySelfEvents.length = 0;
				if (refreshedAny) this.refreshTileEvents();
				this._needsRefresh = false;
			};
		}
	});

	MV.patch({
		id: 'gameplay.interpreter-dispatch',
		phase: 'onload',
		kind: 'transparent',
		patches: ['Game_Interpreter.prototype.executeCommand']
	}, function () {
		// Vanilla executeCommand builds 'command' + command.code on *every* command it runs,
		// then looks that name up twice (once for the typeof guard, once to call it). The
		// string is fresh each time, so Hermes has to intern it into a SymbolID before either
		// lookup can happen. Map183 runs hundreds to low thousands of commands per frame
		// (event #148 alone is a 447-command unconditional parallel process, CE#41 is 2130
		// commands), so that is hundreds of throwaway strings, interns and duplicated lookups
		// per frame inside the ~11 ms/frame 'events+ce' bucket.
		//
		// Cache the name per code and read the method once. Semantics are unchanged: the
		// typeof guard still sees exactly what would be called, and fn.call(this) is identical
		// to this[methodName]() for a method found on the prototype chain. The lookup stays
		// dynamic on purpose -- plugins wrap commandNNN (YEP wraps command356 and others), and
		// some do it per instance, so resolving a code -> function table up front would go
		// stale. Caching only the name keeps all of that working.
		if (typeof global.Game_Interpreter !== 'function') return;
		if (MV.config.nativeInterpreter && typeof __native.interpRun === 'function') return;

		var _cmdNames = [];

		global.Game_Interpreter.prototype.executeCommand = function() {
			var command = this.currentCommand();
			if (command) {
				this._params = command.parameters;
				this._indent = command.indent;
				var code = command.code;
				var methodName = _cmdNames[code];
				if (methodName === undefined) {
					methodName = _cmdNames[code] = 'command' + code;
				}
				var fn = this[methodName];
				if (typeof fn === 'function') {
					if (!fn.call(this)) {
						return false;
					}
				}
				this._index++;
			} else {
				this.terminate();
			}
			return true;
		};
	});

	MV.patch({
		id: 'gameplay.native-interpreter',
		phase: 'onload',
		configFlag: 'nativeInterpreter',
		kind: 'transparent',
		wraps: [
			'Game_Switches.prototype.setValue',
			'Game_Switches.prototype.clear',
			'Game_Variables.prototype.setValue',
			'Game_Variables.prototype.clear',
			'Game_SelfSwitches.prototype.setValue',
			'Game_SelfSwitches.prototype.clear',
			'DataManager.createGameObjects',
			'DataManager.extractSaveContents',
			'Game_Interpreter.prototype.executeCommand',
			'Game_Party.prototype.addActor',
			'Game_Party.prototype.removeActor',
			'Game_Actor.prototype.setup',
			'Game_Actor.prototype.changeClass',
			'Game_Actor.prototype.learnSkill',
			'Game_Actor.prototype.forgetSkill',
			'Game_Actor.prototype.changeEquip',
			'Game_Actor.prototype.forceChangeEquip',
			'Game_Actor.prototype.setName',
			'Game_BattlerBase.prototype.addNewState',
			'Game_BattlerBase.prototype.eraseState',
			'Game_BattlerBase.prototype.clearStates'
		],
		patches: [
			'Game_Interpreter.prototype.update',
			'Game_Interpreter.prototype._mvEvalExpr',
			'Game_Interpreter.prototype._mvEvalScript',
			'Game_Interpreter.prototype._mvSetBattleCallback'
		]
	}, function () {
		if (typeof global.Game_Interpreter !== 'function') return;
		if (typeof __native.interpRun !== 'function') return;

		// Commands overridden by Fear & Hunger plugins (YEP_MessageCore: 101,
		// TinyGetInfoWnd: 126/127/128, OrangeAutoSave: 201, YEP_SaveEventLocations: 203).
		__native.interpSetOverrides([101, 126, 127, 128, 201, 203]);

		// Helpers invoked from native interpreter.cpp for eval() and battle callbacks.
		global.Game_Interpreter.prototype._mvEvalExpr = function(expr) {
			return global.__mvFn('', 'return (' + expr + ')').call(this);
		};
		global.Game_Interpreter.prototype._mvEvalScript = function(script) {
			return global.__mvFn('', script).call(this);
		};
		global.Game_Interpreter.prototype._mvSetBattleCallback = function() {
			global.BattleManager.setEventCallback(function(n) {
				this._branch[this._indent] = n;
			}.bind(this));
		};

		// Compile hot lists (>= 16 commands) on their 2nd run so one-shot lists
		// don't pay compile overhead while repeating events get O(1) branch/jump tables.
		function _getListId(list) {
			if (!list || list.length < 16) return 0;
			var lid = list._mvLid;
			if (lid > 0) return lid;
			var seen = (list._mvSeen || 0) + 1;
			if (seen < 2) {
				Object.defineProperty(list, '_mvSeen', {
					value: seen, enumerable: false, writable: true, configurable: true
				});
				return 0;
			}
			lid = __native.interpCompile(list);
			Object.defineProperty(list, '_mvLid', {
				value: lid, enumerable: false, writable: true, configurable: true
			});
			return lid;
		}
		global.__mvGetInterpListId = _getListId;

		global.Game_Interpreter.prototype.update = function() {
			if (this._list) {
				__native.interpRun(this, _getListId(this._list), 0);
			}
		};

		global.Game_Interpreter.prototype.executeCommand = function() {
			if (this._list) {
				return __native.interpExecSingle(this, _getListId(this._list));
			}
			this.terminate();
			return true;
		};

		// Keep native switch / variable / self-switch mirrors in sync with JS mutations.
		if (typeof global.Game_Switches === 'function') {
			var _swSet = global.Game_Switches.prototype.setValue;
			global.Game_Switches.prototype.setValue = function(id, value) {
				var b = !!value;
				if (this._data && !!this._data[id] === b) return;
				_swSet.call(this, id, value);
				if (id > 0) __native.interpSetSwitch(id | 0, b);
			};
			var _swClr = global.Game_Switches.prototype.clear;
			global.Game_Switches.prototype.clear = function() {
				_swClr.call(this);
				__native.interpReset();
			};
		}
		if (typeof global.Game_Variables === 'function') {
			var _varSet = global.Game_Variables.prototype.setValue;
			global.Game_Variables.prototype.setValue = function(id, value) {
				var v = typeof value === 'number' ? Math.floor(value) : value;
				if (this._data && this._data[id] === v) return;
				_varSet.call(this, id, value);
				if (id > 0) __native.interpSetVar(id | 0, v);
			};
			var _varClr = global.Game_Variables.prototype.clear;
			global.Game_Variables.prototype.clear = function() {
				_varClr.call(this);
				__native.interpReset();
			};
		}
		if (typeof global.Game_SelfSwitches === 'function') {
			var _ssSet = global.Game_SelfSwitches.prototype.setValue;
			global.Game_SelfSwitches.prototype.setValue = function(key, value) {
				var b = !!value;
				if (this._data && !!this._data[key] === b) return;
				_ssSet.call(this, key, value);
				if (Array.isArray(key) && key.length >= 3) {
					__native.interpSetSelfSwitch(key[0] | 0, key[1] | 0, String(key[2]), b);
				}
			};
			var _ssClr = global.Game_SelfSwitches.prototype.clear;
			global.Game_SelfSwitches.prototype.clear = function() {
				_ssClr.call(this);
				__native.interpReset();
			};
		}
		if (typeof global.DataManager === 'object' && global.DataManager) {
			var _dmCreate = global.DataManager.createGameObjects;
			global.DataManager.createGameObjects = function() {
				__native.interpReset();
				return _dmCreate.apply(this, arguments);
			};
			var _dmExtract = global.DataManager.extractSaveContents;
			global.DataManager.extractSaveContents = function() {
				__native.interpReset();
				return _dmExtract.apply(this, arguments);
			};
		}

		// Keep native Actor mirror (111 type 4) invalidated on actor/party mutations.
		if (typeof global.Game_Party === 'function') {
			var _gpAdd = global.Game_Party.prototype.addActor;
			global.Game_Party.prototype.addActor = function(actorId) {
				_gpAdd.apply(this, arguments);
				__native.interpInvalidateActor(actorId | 0);
			};
			var _gpRem = global.Game_Party.prototype.removeActor;
			global.Game_Party.prototype.removeActor = function(actorId) {
				_gpRem.apply(this, arguments);
				__native.interpInvalidateActor(actorId | 0);
			};
		}
		if (typeof global.Game_Actor === 'function') {
			var _gaMethods = ['setup', 'changeClass', 'learnSkill', 'forgetSkill', 'changeEquip', 'forceChangeEquip', 'setName'];
			for (var mi = 0; mi < _gaMethods.length; mi++) {
				(function(m) {
					var orig = global.Game_Actor.prototype[m];
					if (typeof orig === 'function') {
						global.Game_Actor.prototype[m] = function() {
							var r = orig.apply(this, arguments);
							__native.interpInvalidateActor(this._actorId | 0);
							return r;
						};
					}
				})(_gaMethods[mi]);
			}
		}
		if (typeof global.Game_BattlerBase === 'function') {
			var _gbMethods = ['addNewState', 'eraseState', 'clearStates'];
			for (var bi = 0; bi < _gbMethods.length; bi++) {
				(function(m) {
					var orig = global.Game_BattlerBase.prototype[m];
					if (typeof orig === 'function') {
						global.Game_BattlerBase.prototype[m] = function() {
							var r = orig.apply(this, arguments);
							if (this.isActor && this.isActor()) {
								__native.interpInvalidateActor(this._actorId | 0);
							}
							return r;
						};
					}
				})(_gbMethods[bi]);
			}
		}
	});

	MV.patch({
		id: 'gameplay.events',
		phase: 'onload',
		configFlag: 'throttleEvents',
		kind: 'approximation',
		// setupEvents is owned by 'gameplay.map-refresh', and setImage/requestAnimation/
		// requestBalloon by 'render.lazy-character-sprites' (render.js loads first);
		// this patch only decorates those.
		wraps: [
			'Game_Map.prototype.setupEvents',
			'Game_CharacterBase.prototype.setImage',
			'Game_CharacterBase.prototype.requestAnimation',
			'Game_Character.prototype.requestBalloon',
			// owned by 'gameplay.map-refresh'; decorated here to detect real state changes
			'Game_Switches.prototype.setValue',
			'Game_SelfSwitches.prototype.setValue'
		],
		patches: [
			'Game_Map.prototype.events',
			'Game_Event.prototype.start',
			'Game_Event.prototype.clearStartingFlag',
			'Game_Event.prototype.refresh',
			'Game_Map.prototype.isAnyEventStarting',
			'Game_Map.prototype.isAnyEventStartingQuick',
			'Game_Map.prototype.updateEvents',
			'Game_Character.prototype.forceMoveRoute',
			'Game_CharacterBase.prototype.jump',
			'Game_CharacterBase.prototype.moveStraight',
			'Game_CharacterBase.prototype.moveDiagonally',
			'Game_CharacterBase.prototype.setStepAnime',
			'Game_Battler.prototype.addState',
			'Game_Battler.prototype.removeState'
		]
	}, function () {
		// Distance-based throttling for Game_Map.updateEvents (no per-event JSI timer overhead!)
		if (typeof global.Game_Map === 'function') {
			var _vitaEvtFrame = 0;
			// Game_Map.events() builds a fresh filtered copy of _events on every call, and
			// isEventRunning() -> isAnyEventStarting() walks every event through a closure. Both run
			// many times per frame (player/encounter/menu/destination checks), costing ~1.2 ms each on
			// 270-event maps. _events is only (re)built in setupEvents, so cache the filtered list by
			// array identity. Cache lives in closure variables so JsonEx.stringify($gameMap) never sees it.
			var _evListSrc = null, _evList = null;
			global.Game_Map.prototype.events = function() {
				var src = this._events;
				if (src !== _evListSrc || !_evList) {
					_evList = src.filter(function(event) { return !!event; });
					_evListSrc = src;
				}
				return _evList;
			};
			// O(1) "any event starting" via a counter kept in sync by wrapping Game_Event.start /
			// clearStartingFlag (the only writers of _starting; page changes go through clearStartingFlag).
			// On a JS call costing ~2 us on Vita, even a plain 271-event isStarting() loop is ~0.5 ms and
			// it runs from encounter/menu/destination/player/interpreter checks every frame.
			// The counter is rebuilt whenever $gameMap._events changes identity (map change, save load).
			var _stCount = 0, _stSrc = null;
			if (typeof global.Game_Event === 'function') {
				var _origEvStart = global.Game_Event.prototype.start;
				global.Game_Event.prototype.start = function() {
					var was = this._starting;
					_origEvStart.apply(this, arguments);
					if (!was && this._starting) _stCount++;
				};
				var _origEvClear = global.Game_Event.prototype.clearStartingFlag;
				global.Game_Event.prototype.clearStartingFlag = function() {
					var was = this._starting;
					_origEvClear.apply(this, arguments);
					if (was && !this._starting && _stCount > 0) _stCount--;
				};
			}
			global.Game_Map.prototype.isAnyEventStarting = function() {
				var src = this._events;
				if (src !== _stSrc) {
					_stSrc = src;
					_stCount = 0;
					for (var i = 0, n = src.length; i < n; i++) {
						var e = src[i];
						if (e && e._starting) _stCount++;
					}
				}
				return _stCount > 0;
			};
			// YEP_StopMapMovement calls this once per moving event per frame (full _events scan each time).
			if (typeof global.Game_Map.prototype.isAnyEventStartingQuick === 'function') {
				global.Game_Map.prototype.isAnyEventStartingQuick = global.Game_Map.prototype.isAnyEventStarting;
			}
			// Deep-profiler hooks (see "EvProf"/"MapProf" logs). Set to false to remove the per-event timing cost.
			var _DEEP_PROF = !!MV.config.deepEventProfile;
			var _evCost = {}, _evCalls = {}, _evTrig = {}, _ceCost = {}, _evTotalCalls = 0;
			global.__mvEvProf = { cost: _evCost, calls: _evCalls, trig: _evTrig, ceCost: _ceCost };
			function _updEv(ev) {
				if (!_DEEP_PROF) { ev.update(); return; }
				var t = __native.now();
				ev.update();
				var d = __native.now() - t;
				var id = ev._eventId;
				_evCost[id] = (_evCost[id] || 0) + d;
				_evCalls[id] = (_evCalls[id] || 0) + 1;
				_evTrig[id] = ev._trigger;
				_evTotalCalls++;
			}
			function _updCe(ce) {
				if (!_DEEP_PROF) { ce.update(); return; }
				var t = __native.now();
				ce.update();
				var id = ce._commonEventId;
				_ceCost[id] = (_ceCost[id] || 0) + (__native.now() - t);
			}

			// --- Common events: a shared per-frame command budget ---
			// Game_Interpreter.update() runs `while (isRunning())` and only stops at a wait, a
			// scene change, or checkFreeze()'s 100,000-command ceiling. The outfit-change family
			// (CE#39/41/42/43/44/50/65, all gated on switch 79, ~12,400 commands and all live at
			// once) only waits at the very ends of its lists -- `Wait 1` at index 0 and `Wait 5`
			// as the penultimate command -- so one update executes an entire list and restarts:
			// CE#41 is 2,130 commands (~28 ms).
			//
			// Those two waits are the whole list's pacing and nothing else interrupts the pass,
			// but ~20 other parallel common events are mostly *made* of waits (see _ageCeWaits
			// below), so skipping an update is not free for them the way it is here.
			//
			// Rate-throttling them to 1/16 kept the average tolerable but turned the cost into a
			// ~28 ms hitch every 16 frames. Instead, run every common event every frame but stop
			// after a shared budget of commands; an interpreter that is cut off stays running and
			// resumes exactly where it left off on the next frame. Same work, flat frame cost.
			var _ceCursor = 0;
			var _cePartial = -1;   // index of the common event currently cut off part-way

			// Game_Interpreter.update()'s loop with a deadline. checkFreeze() is deliberately not
			// called: its only purpose is runaway protection, which the deadline now provides.
			//
			// The budget is a time budget, not a command count. Two things make command counts a
			// bad proxy: command111 skips untaken branches by advancing _index without going
			// through executeCommand(), so these 1,100-2,300 command lists only *execute* ~200
			// commands per pass; and per-command cost ranges from ~13 us (CE#41) to ~180 us
			// (CE#73) depending on the mix of scripts and image changes. A 192-command budget
			// turned out to be roughly one full pass of a big common event per frame, i.e. ~16x
			// the throughput of the 1/16 rate it replaced.
			//
			// now() is a JSI host call, so it is checked once every 4 commands. Overshoot is
			// therefore bounded by 4 commands: a common event that completes just before the
			// deadline lets the next one start and run up to 4 commands before its first check.
			function _ceRun(ce, deadline) {
				var interp = ce._interpreter;
				if (!interp) return 0;
				if (!interp.isRunning()) interp.setup(ce.list());
				if (MV.config.nativeInterpreter && typeof __native.interpRun === 'function' && interp._list) {
					var lid = global.__mvGetInterpListId ? global.__mvGetInterpListId(interp._list) : 0;
					return __native.interpRun(interp, lid, deadline);
				}
				var n = 0;
				while (interp.isRunning()) {
					if (interp.updateChild() || interp.updateWait()) break;
					if (global.SceneManager.isSceneChanging()) break;
					if (!interp.executeCommand()) break;
					n++;
					if ((n & 3) === 0 && __native.now() >= deadline) break;
				}
				return n;
			}

			function _ceRunProf(ce, deadline) {
				if (!_DEEP_PROF) return _ceRun(ce, deadline);
				var t = __native.now();
				var n = _ceRun(ce, deadline);
				var id = ce._commonEventId;
				_ceCost[id] = (_ceCost[id] || 0) + (__native.now() - t);
				return n;
			}

			// Common events that bypass the budget and run to completion every frame, from
			// MV.config.uncappedCommonEvents. Entries may be ids or names, e.g. [88] or ['DASH'].
			// Cached by array identity and length, so replacing (or push/pop-ing) the array at
			// runtime is picked up on the next frame.
			var _uncapSrc = null, _uncapLen = -1, _uncapMap = null;
			var _ceNames = null, _ceNamesSrc = null;

			function _uncapped() {
				var arr = MV.config.uncappedCommonEvents;
				var len = arr ? arr.length : 0;
				if (global.$dataCommonEvents !== _ceNamesSrc) {
					// Database (re)loaded: drop the cached name lookup and the resolved ids.
					_ceNames = null;
					_ceNamesSrc = global.$dataCommonEvents;
					_uncapMap = null;
				}
				if (arr === _uncapSrc && len === _uncapLen && _uncapMap !== null) return _uncapMap;
				var m = Object.create(null);
				for (var i = 0; i < len; i++) {
					var v = arr[i];
					if (typeof v === 'number') {
						m[v] = true;
						continue;
					}
					if (_ceNames === null) {
						// The lazy CommonEvents stubs keep .name, so this does not force any
						// command list to load.
						_ceNames = Object.create(null);
						var all = global.$dataCommonEvents || [];
						for (var j = 1; j < all.length; j++) {
							if (all[j] && all[j].name) _ceNames[all[j].name] = j;
						}
					}
					var id = _ceNames[v];
					if (id !== undefined) m[id] = true;
					else console.warn('MV: uncappedCommonEvents: no common event named ' + v);
				}
				_uncapSrc = arr;
				_uncapLen = len;
				_uncapMap = m;
				return m;
			}

			// --- Budget boost after a real game-state change ---
			// The outfit-change common events are pollers: CE#41 alone tests 63 switches and
			// 30 actor states, then calls setCharacterImage/setFaceImage/setBattlerImage. The
			// limb-loss flags are switches (mercenary_leg1, guard1_R_leg, ...), so a scripted
			// dismemberment only shows up once the poller's cycle reaches it. At the idle
			// budget that cycle takes ~2 s, which made sprite changes visibly lag.
			//
			// So a real change to a switch, variable, self switch or actor state raises the
			// budget for a short window, finishing the poll cycle in ~0.4 s. Steady-state
			// polling cannot retrigger it: the writes a poller makes are no-ops, and the
			// before/after comparison below only fires when a value actually changed.
			// Deliberately NOT triggered by variable writes. Six parallel common events are
			// timers that add to or subtract from a variable on every pass (CE#148 TIMER,
			// CE#231 TIMER_buckman, CE#223 God_prayers, CE#288 TORCH_TIMER, CE#213
			// CUBE-COOLDOWN, CE#82 Demon Baby_GROWING), so a variable-sensitive trigger holds
			// the boost on permanently and costs the whole difference between the two budgets.
			// The flags that drive sprite changes are switches, and a poller's switch writes
			// are no-ops (MV's command 121 assigns a fixed value; there is no toggle), so
			// switches, self switches and real state changes are safe triggers.
			var _boostFrames = 0;
			var _boostOnFrames = 0, _boostTotalFrames = 0;

			function _bumpBoost() {
				// Does not extend an already-running boost: one change gives exactly one
				// window, so a burst of writes during a cutscene cannot stack indefinitely.
				if (_boostFrames > 0) return;
				_boostFrames = +MV.config.commonEventBoostFrames || 0;
			}

			function _hookStateWrite(proto, name) {
				if (!proto || typeof proto[name] !== 'function') return;
				var orig = proto[name];
				proto[name] = function(id) {
					var data = this._data;
					var before = data ? data[id] : undefined;
					var r = orig.apply(this, arguments);
					data = this._data;
					if (data && data[id] !== before) _bumpBoost();
					return r;
				};
			}
			function _hookSelfSwitch(proto, name) {
				if (!proto || typeof proto[name] !== 'function') return;
				var orig = proto[name];
				proto[name] = function(key, value) {
					var before = this.value ? this.value(key) : undefined;
					var r = orig.apply(this, arguments);
					if (this.value && this.value(key) !== before) _bumpBoost();
					return r;
				};
			}
			function _hookStateChange(proto, name) {
				if (!proto || typeof proto[name] !== 'function') return;
				var orig = proto[name];
				proto[name] = function(stateId) {
					var before = this.isStateAffected ? this.isStateAffected(stateId) : undefined;
					var r = orig.apply(this, arguments);
					if (this.isStateAffected && this.isStateAffected(stateId) !== before) _bumpBoost();
					return r;
				};
			}
			_hookStateWrite(global.Game_Switches && global.Game_Switches.prototype, 'setValue');
			_hookSelfSwitch(global.Game_SelfSwitches && global.Game_SelfSwitches.prototype, 'setValue');
			_hookStateChange(global.Game_Battler && global.Game_Battler.prototype, 'addState');
			_hookStateChange(global.Game_Battler && global.Game_Battler.prototype, 'removeState');

			// Duty cycle, so a pathological trigger is visible in the next log instead of
			// silently costing frame time. Reported by debug.js as ceBoost=NN%.
			global.__mvCeBoostDuty = function() {
				var pct = _boostTotalFrames > 0 ? (100 * _boostOnFrames / _boostTotalFrames) : 0;
				_boostOnFrames = 0;
				_boostTotalFrames = 0;
				return pct;
			};

			// Same idea for the message cap below: reported as ceMsg=NN% so it is visible
			// how much of a 60-frame window actually ran at the reduced budget.
			var _msgOnFrames = 0, _msgTotalFrames = 0;
			global.__mvCeMsgDuty = function() {
				var pct = _msgTotalFrames > 0 ? (100 * _msgOnFrames / _msgTotalFrames) : 0;
				_msgOnFrames = 0;
				_msgTotalFrames = 0;
				return pct;
			};

			// --- Wait aging: every live common event ages its wait once per frame ---
			// _waitCount is decremented once per *update call*, not once per frame (vanilla
			// updateWaitCount, and interpreter.cpp's equivalent at the top of interpRun). Both
			// schedulers below update a common event on only a fraction of frames, so without
			// this pass a `Wait N` command takes N update calls rather than N frames and every
			// frame-timed common event runs slow by exactly the fraction of frames it is skipped.
			//
			// That is the game's whole clock: CE#148 TIMER (Wait 60 -> var 155 seconds, carried
			// into 156/157), the 14 HUNGER_of_* events (Wait 400/800), CE#304 Miasma_check
			// (Wait 900), CE#288 TORCH_TIMER, CE#107 Small_PARANOIA, CE#140 PANOPHOBIA and
			// CE#223 God_prayers. Same bug the parallel *map* event path already compensates
			// for in updateEvents below ('Keep Wait N commands ticking at real 1:1 frame rate').
			//
			// Ageing is independent of the budget: it is a property read per common event, costs
			// no interpreter time, and must still happen on frames where the budget is exhausted
			// or zero. A common event that consumed a wait here does NOT execute commands on the
			// same frame -- vanilla's updateWaitCount returns true and breaks out of the update
			// loop -- and the interpreter decrements the wait itself on the frame the Wait
			// command runs, so double-counting either way would make waits finish a frame early.
			// _ceWaited records which ones aged so the schedulers below can skip exactly those.
			//
			// Scratch array rather than a flag on the interpreter: $gameMap._commonEvents (and
			// so each _interpreter) goes through JsonEx into every save.
			var _ceWaited = [];

			// `Wait N` lands in whichever interpreter is deepest in the child chain, and vanilla
			// decrements exactly one level per update call (updateChild recurses before
			// updateWaitCount). A scene invoked with `Common Event` does all of its waiting
			// there, so ageing only the top level leaves those waits running at the throttled
			// rate. _list rather than isRunning() to keep this off the JSI call path.
			function _deepestInterp(interp) {
				var child = interp._childInterpreter;
				while (child && child._list) {
					interp = child;
					child = interp._childInterpreter;
				}
				return interp;
			}

			function _ageCeWaits(ces, uncap, nCe) {
				for (var i = 0; i < nCe; i++) {
					_ceWaited[i] = 0;
					var ce = ces[i];
					var interp = ce._interpreter;
					// Uncapped common events already update every frame and age their own wait.
					if (!interp || uncap[ce._commonEventId]) continue;
					var deep = _deepestInterp(interp);
					var w = deep._waitCount;
					if (w > 0) {
						deep._waitCount = w - 1;
						_ceWaited[i] = 1;
					}
				}
			}

			var _capCe = !!MV.config.capCommonEvents;
			function _updateCommonEvents(ces) {
				var nCe = ces.length;
				if (nCe === 0) return;
				var uncap = _uncapped();
				_ageCeWaits(ces, uncap, nCe);
				if (!_capCe) {
					// Previous behaviour: the uncapped list at full rate, everything else at 1/16.
					for (var j = 0; j < nCe; j++) {
						var c0 = ces[j];
						if (uncap[c0._commonEventId]) { _updCe(c0); continue; }
						// Waits aged at 1:1 above; only command execution stays at 1/16.
						if (_ceWaited[j]) continue;
						if (((j + _vitaEvtFrame) & 15) === 0) _updCe(c0);
					}
					return;
				}
				// Uncapped common events run first and outside the budget (DASH by default: it is
				// short and drives movement speed, so it must not lag behind the input).
				for (var d = 0; d < nCe; d++) {
					if (uncap[ces[d]._commonEventId]) _updCe(ces[d]);
				}
				var ms = +MV.config.commonEventBudgetMs;
				_boostTotalFrames++;
				if (_boostFrames > 0) {
					_boostFrames--;
					_boostOnFrames++;
					var boost = +MV.config.commonEventBoostMs;
					if (boost > ms) ms = boost;
				}
				// While a message, choice or number input is on screen the player cannot
				// move, so the pollers have nothing to react to -- but Window_Message is
				// rasterizing glyphs into its contents bitmap every frame, on a map where
				// the frame is already sitting on the 33.3 ms deadline. So cap the budget
				// while that is true and give the text the room instead.
				//
				// This mostly exists to suppress the *boost*, not the idle budget: dialogue
				// writes switches and self switches constantly, so _bumpBoost keeps firing
				// and ceBoost is routinely 70%+ in exactly these frames, which is where the
				// 10 ms comes from.
				//
				// Safe to starve them: the uncapped list has already run above (DASH, so
				// input stays at full rate), and a cut-off interpreter is suspended rather
				// than reset -- it resumes at the same command once the message closes. A
				// parallel common event that opened the message itself is sitting in
				// updateWaitMode('message') and needs no CPU to keep waiting; the window
				// advances the text, not the interpreter, so this cannot deadlock.
				_msgTotalFrames++;
				var msgCap = +MV.config.commonEventMessageMs;
				if (msgCap >= 0 && global.$gameMessage && global.$gameMessage.isBusy()) {
					_msgOnFrames++;
					if (ms > msgCap) ms = msgCap;
				}
				if (!(ms > 0)) return;
				var deadline = __native.now() + ms;

				// Resume whatever was cut off last frame before starting anything else. A
				// suspended Game_Interpreter keeps its command list reachable, and the lazy
				// CommonEvents loader can only free a list that nothing references (it evicts
				// from its own cache past 128 entries). Round-robin across partial passes left
				// up to 69 of these 1,100-2,300 command arrays pinned at once, which is a large
				// permanent JS-heap increase; finishing one pass before starting the next keeps
				// it to a single list.
				var start = _ceCursor % nCe;
				if (_cePartial >= 0 && _cePartial < nCe) {
					var p = ces[_cePartial];
					if (p && p._interpreter && p._interpreter.isRunning() && !uncap[p._commonEventId]) {
						start = _cePartial;
					} else {
						_cePartial = -1;
					}
				}
				for (var k = 0; k < nCe; k++) {
					var idx = (start + k) % nCe;
					var ce = ces[idx];
					if (uncap[ce._commonEventId] || !ce._interpreter) continue;
					// Aged its wait this frame (above): vanilla breaks out of the update loop
					// without executing, and running it here would spend the wait twice. Also
					// keeps the budget for common events that actually have commands to run,
					// instead of spending round-robin turns on ones that only decrement.
					if (_ceWaited[idx]) continue;
					var used = _ceRunProf(ce, deadline);
					if (used > 0 && ce._interpreter.isRunning()) {
						// Cut off part-way: come back to this one before any other.
						_cePartial = idx;
						return;
					}
					if (_cePartial === idx) _cePartial = -1;
					if (__native.now() >= deadline) break;
				}
				// Hand the first turn to the next *eligible* common event. Advancing by one raw
				// slot would give the neighbour of every skipped slot (uncapped, or switch off)
				// two turns per cycle; advancing to whichever event last used budget would starve
				// one that only ever received another's leftovers.
				for (var a = 1; a <= nCe; a++) {
					var cand = (start + a) % nCe;
					var cc = ces[cand];
					if (!uncap[cc._commonEventId] && cc._interpreter) {
						_ceCursor = cand;
						break;
					}
				}
			}
			global.__mvEvProfTotalCalls = function() { var n = _evTotalCalls; _evTotalCalls = 0; return n; };
			// --- Per-event classification (avoids re-deriving it every frame) ---
			// The loop below used to read ~12 properties per event per frame just to decide what
			// to skip, which is why frame time scaled with map size rather than with the amount
			// of work actually done (24 of 328 events update per frame on Map001, but all 328
			// were inspected). The static part of that decision only changes when a page changes,
			// so it is cached on the event as _mvCls and the cheap frame-stagger test runs first.
			//
			// Rates are unchanged: an event updates on exactly the same frames as before.
			var CLS_INERT = 0;      // stationary, non-parallel, non-autorun
			var CLS_ANIM = 1;       // as CLS_INERT but with stepAnime (2x rate)
			var CLS_PARALLEL = 2;   // trigger 4
			var CLS_AUTORUN = 3;    // trigger 3
			var CLS_ACTIVE = 4;     // self-moving, chase-capable, or temporarily busy

			function _classify(ev) {
				var tr = ev._trigger;
				if (tr === 3) return CLS_AUTORUN;
				if (tr === 4) return CLS_PARALLEL;
				if (ev._moveType !== 0 || ev._chaseRange > 0 || ev._fleeRange > 0) return CLS_ACTIVE;
				return ev._stepAnime ? CLS_ANIM : CLS_INERT;
			}

			// Classification lives in closure-side arrays indexed by event id, NOT on the event
			// objects: Game_Event instances are serialized by JsonEx.stringify($gameMap) on save,
			// so per-event caches must stay out of them.
			var _cls = null;        // eventId -> CLS_*
			var _clsBase = null;    // eventId -> static CLS_* to fall back to once settled
			var _clsCheck = null;   // eventId -> is this a *_check hit poller?
			var _clsSrc = null;     // $gameMap._events identity these arrays describe

			// Hit detection in this game is a parallel event polling for an exact tile match
			// between the player and a projectile (arrow_check vs arrow_player/arrow1/
			// heavyarrow1, backstab_check vs backstab). Throttled to 1 frame in 8, those pollers
			// miss a projectile moving at moveSpeed 6 (a tile every 2-4 frames), so arrows pass
			// through the player. Full rate for a short window after any fast event step.
			// moveSpeed 6 is the filter: speed 5 is used by 9008 ordinary pages, 6 only by
			// projectiles and 'backstab'.
			var _fastMoveFrames = 0;
			var kFastMoveBoostFrames = 12;

			function _isHitCheck(name) {
				return typeof name === 'string' && name.length > 6 &&
					name.slice(-6) === '_check';
			}

			function _clsReset() {
				_cls = null;
				_clsBase = null;
				_clsCheck = null;
				_clsSrc = null;
			}

			function _clsEnsure(map) {
				if (_cls !== null && _clsSrc === map._events) return;
				var n = map._events.length;
				_cls = new Array(n);
				_clsBase = new Array(n);
				_clsCheck = new Array(n);
				_clsSrc = map._events;
				var evs = map.events();
				for (var i = 0; i < evs.length; i++) {
					var ev = evs[i];
					var id = ev._eventId;
					var base = _classify(ev);
					_clsBase[id] = base;
					_cls[id] = (base < CLS_PARALLEL && !_settled(ev)) ? CLS_ACTIVE : base;
					var evd = ev.event();
					_clsCheck[id] = !!(evd && _isHitCheck(evd.name));
				}
			}

			// An otherwise inert event becomes busy at runtime (forced move route, jump, a step of
			// movement, a balloon or an animation). Those are promoted to CLS_ACTIVE by the hooks
			// below and demoted again once they settle, so the fast skip can never starve them.
			function _promote(ev) {
				if (_cls === null) return;
				var id = ev._eventId;
				if (id === undefined) return;
				if (_cls[id] !== undefined && _cls[id] < CLS_PARALLEL) _cls[id] = CLS_ACTIVE;
			}

			var _GC = global.Game_Character, _GCB = global.Game_CharacterBase;
			function _hookPromote(proto, name) {
				if (!proto || typeof proto[name] !== 'function') return;
				var orig = proto[name];
				proto[name] = function() {
					var r = orig.apply(this, arguments);
					if (this._eventId !== undefined) _promote(this);
					return r;
				};
			}
			// As _hookPromote, but also opens the hit-poller boost window. Movement only: an
			// image or balloon change is not a projectile step.
			function _hookPromoteMove(proto, name) {
				if (!proto || typeof proto[name] !== 'function') return;
				var orig = proto[name];
				proto[name] = function() {
					var r = orig.apply(this, arguments);
					if (this._eventId !== undefined) {
						_promote(this);
						if (this._moveSpeed >= 6) _fastMoveFrames = kFastMoveBoostFrames;
					}
					return r;
				};
			}
			if (_GC) {
				_hookPromote(_GC.prototype, 'forceMoveRoute');
				_hookPromote(_GC.prototype, 'requestBalloon');
			}
			if (_GCB) {
				_hookPromoteMove(_GCB.prototype, 'jump');
				_hookPromoteMove(_GCB.prototype, 'moveStraight');
				_hookPromoteMove(_GCB.prototype, 'moveDiagonally');
				_hookPromote(_GCB.prototype, 'requestAnimation');
				_hookPromote(_GCB.prototype, 'setImage');
			}

			// Re-classify on page change and on stepAnime changes (move route commands can toggle
			// it) -- the only places the static half of the classification changes.
			if (typeof global.Game_Event === 'function') {
				var _origEvRefreshCls = global.Game_Event.prototype.refresh;
				global.Game_Event.prototype.refresh = function() {
					_origEvRefreshCls.call(this);
					if (_cls === null) return;
					var id = this._eventId;
					if (id === undefined || _clsBase[id] === undefined) return;
					var base = _classify(this);
					_clsBase[id] = base;
					if (_cls[id] < CLS_PARALLEL || base >= CLS_PARALLEL) _cls[id] = base;
				};
			}
			if (_GCB && typeof _GCB.prototype.setStepAnime === 'function') {
				var _origSetStepAnime = _GCB.prototype.setStepAnime;
				_GCB.prototype.setStepAnime = function(stepAnime) {
					_origSetStepAnime.call(this, stepAnime);
					var id = this._eventId;
					if (_cls === null || id === undefined || _clsBase[id] === undefined) return;
					_clsBase[id] = _classify(this);
					if (_cls[id] < CLS_PARALLEL) _cls[id] = _clsBase[id];
				};
			}
			// Map change / save load: _events is replaced, so drop the arrays.
			var _origClsSetupEvents = global.Game_Map.prototype.setupEvents;
			global.Game_Map.prototype.setupEvents = function() {
				_origClsSetupEvents.call(this);
				_clsReset();
				// _commonEvents is rebuilt too, so the saved indices no longer mean anything.
				_ceCursor = 0;
				_cePartial = -1;
			};

			function _settled(ev) {
				return ev._realX === ev._x && ev._realY === ev._y && ev._jumpCount <= 0 &&
					!ev._moveRouteForcing && !ev._balloonId && !ev._animationId &&
					!ev._chasePlayer && !ev._fleePlayer && !ev._returnPhase;
			}

			global.Game_Map.prototype.updateEvents = function() {
				_vitaEvtFrame++;
				var f = _vitaEvtFrame;
				var cx = this._displayX + 8.5;
				var cy = this._displayY + 6.5;
				var events = this.events();
				var nEv = events.length;
				var dense = nEv > 20;
				var veryDense = nEv > 100;
				var shiftHeld = (typeof global.Input === 'object' && global.Input && global.Input.isPressed('shift'));
				if (_fastMoveFrames > 0) _fastMoveFrames--;
				_clsEnsure(this);
				// Safety net: every 64th frame re-derive the class, so any runtime state change
				// not covered by the promote hooks self-corrects within about a second.
				var sweep = (f & 63) === 0;
				var cl = _cls, clb = _clsBase;
				for (var i = 0; i < nEv; i++) {
					var ev = events[i];
					if (!ev) continue;
					var id = ev._eventId;
					var cls = cl[id];
					if (cls === undefined || sweep) {
						var base = _classify(ev);
						clb[id] = base;
						cls = (base < CLS_PARALLEL && !_settled(ev)) ? CLS_ACTIVE : base;
						cl[id] = cls;
					}
					if (cls === CLS_INERT || cls === CLS_ANIM) {
						// Cheapest path first: most inert events are skipped on most frames, so
						// this must not touch any further properties of the event.
						var phase = id + f;
						var smask = (cls === CLS_ANIM) ? 1 : 3;
						if (veryDense && (phase & smask) !== 0 && (phase & 31) !== 0) {
							continue;
						}
						var dx = ev._realX - cx;
						var dy = ev._realY - cy;
						if (dx >= -10 && dx <= 10 && dy >= -8 && dy <= 8) {
							if (!veryDense || (phase & smask) === 0) {
								_updEv(ev);
							}
						} else if ((phase & (veryDense ? 31 : 15)) === 0) {
							_updEv(ev);
						}
					} else if (cls === CLS_AUTORUN) {
						_updEv(ev);
					} else if (cls === CLS_PARALLEL) {
						var itp = ev._interpreter;
						var deep = (itp && itp._list) ? _deepestInterp(itp) : null;
						if (deep !== null) {
							// Mid-pass. A pass that stopped anywhere other than a `Wait` is
							// blocked on the scene (a message, a forced move route, a child
							// common event) and has to resume on the frame that clears, not up
							// to 8 frames later -- that stall is the gap between the text boxes
							// of a cutscene called from a parallel event. Only `Wait N` is
							// throttleable, and ageing it every frame ends it when vanilla would.
							if (deep._waitCount > 0) {
								if (--deep._waitCount <= 0) _updEv(ev);
							} else {
								_updEv(ev);
							}
						} else {
							// Between passes: stagger on dense maps (every 8th frame). *_check
							// pollers go to full rate while a projectile is in flight, or every
							// 2nd frame while the bow button is held.
							var mask;
							if (!dense) {
								mask = 0;
							} else if (_clsCheck[id]) {
								mask = _fastMoveFrames > 0 ? 0 : (shiftHeld ? 1 : 7);
							} else {
								mask = 7;
							}
							if (mask === 0 || ((id + f) & mask) === 0) {
								_updEv(ev);
							}
						}
					} else {
						// CLS_ACTIVE: moving, chasing, or temporarily busy -> full rate.
						_updEv(ev);
						var b = clb[id];
						if (b !== undefined && b < CLS_PARALLEL && _settled(ev)) {
							cl[id] = b;
						}
					}
				}
				_updateCommonEvents(this._commonEvents);
			};
		}
	});
