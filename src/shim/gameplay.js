    // ===================================================================
    // gameplay.js - map refresh, event updates, pathfinding, timing
    // ===================================================================

    FH.patch({
        id: 'gameplay.map-refresh',
        phase: 'onload',
        flag: 'incrementalRefresh',
        kind: 'approximation',
        patches: [
            'Game_Switches.prototype.setValue',
            'Game_Variables.prototype.setValue',
            'Game_Map.prototype.requestRefresh',
            'Game_Map.prototype.setupEvents',
            'Game_Map.prototype.refresh'
        ]
    }, function () {
        // --- Eliminate 73ms/frame Game_Map.refresh() storm on dense maps (Map001: 328 events) ---
        // 1) Skip onChange/requestRefresh when a switch/variable is written with the SAME value.
        // 2) Track which switchIds/variableIds changed and only refresh dependent events!
        // NOTE: Keep dependency caches in closure vars (NOT on $gameMap) so JsonEx.stringify($gameMap)
        // never serializes them when saving (which previously caused Hermes GCBase::oom!).
        if (typeof global.Game_Switches === 'function' && typeof global.Game_Variables === 'function' && typeof global.Game_Map === 'function') {
            var _dirtySwitches = [];
            var _dirtyVars = [];
            var _forceFullRefresh = true;
            var _vitaMapRef = null;
            var _vitaSwDeps = null;
            var _vitaVarDeps = null;
            var _vitaCeSwDeps = null;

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

                // Build switch/variable -> event dependency maps for incremental refresh.
                // (The filtered events() list is cached by 'gameplay.events' instead.)
                var swDeps = {};
                var varDeps = {};
                for (var i = 0; i < this._events.length; i++) {
                    var ev = this._events[i];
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
                for (var j = 0; j < this._commonEvents.length; j++) {
                    var ce = this._commonEvents[j];
                    var ceData = ce && ce.event();
                    if (ceData && ceData.switchId) {
                        if (!ceSwDeps[ceData.switchId]) ceSwDeps[ceData.switchId] = [];
                        ceSwDeps[ceData.switchId].push(ce);
                    }
                }
                _vitaMapRef = this;
                _vitaSwDeps = swDeps;
                _vitaVarDeps = varDeps;
                _vitaCeSwDeps = ceSwDeps;
            };

            var _origMapRefresh = global.Game_Map.prototype.refresh;
            global.Game_Map.prototype.refresh = function() {
                if (_forceFullRefresh || this !== _vitaMapRef || !_vitaSwDeps) {
                    _forceFullRefresh = false;
                    _dirtySwitches.length = 0;
                    _dirtyVars.length = 0;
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
                _dirtySwitches.length = 0;
                _dirtyVars.length = 0;
                if (refreshedAny) this.refreshTileEvents();
                this._needsRefresh = false;
            };
        }
    });

    FH.patch({
        id: 'gameplay.speed-scale',
        phase: 'onload',
        requires: ['SceneManager'],
        flag: 'speedScale',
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
            // whole call), so it is gated on FH.flags.profile. t0 is always needed:
            // the speed scale is derived from it.
            var _perfFrames = 0, _perfUpdMs = 0, _perfRenMs = 0, _perfUpdMax = 0;
            var _lastFrameMs = __native.now();
            var PROF = !!FH.flags.profile;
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

    FH.patch({
        id: 'gameplay.interpreter-dispatch',
        phase: 'onload',
        flag: 'fastInterpreter',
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

    FH.patch({
        id: 'gameplay.frame-cap',
        phase: 'onload',
        requires: ['SceneManager'],
        kind: 'approximation',
        patches: ['Scene_Base.prototype.start']
    }, function () {
        // The frame cap exists to even out pacing on dense maps, where a frame already costs
        // 25-35 ms. Applying it to every scene was wrong: RPG Maker MV times battle
        // animations, action sequences, window open/close and message speed in *frames*, and
        // unlike map movement (gameplay.speed-scale) none of that is compensated for frame
        // delta. A battle frame costs only 13-19 ms, so capping battle to 30 FPS made every
        // animation there take twice as long in wall-clock terms.
        //
        // So the cap is applied only to the scenes listed in FH.flags.frameCapScenes;
        // everything else runs uncapped and keeps MV's intended 60 FPS timing.
        if (typeof global.Scene_Base !== 'function' || typeof __native.setFrameCap !== 'function') {
            return;
        }
        var names = Object.create(null);
        var list = FH.flags.frameCapScenes || [];
        for (var i = 0; i < list.length; i++) names[list[i]] = true;

        var applied = -1;
        function _applyCap(scene) {
            var ctor = scene && scene.constructor;
            var fps = (ctor && names[ctor.name]) ? (+FH.flags.frameCap || 0) : 0;
            if (fps === applied) return;
            applied = fps;
            __native.setFrameCap(fps);
        }

        var _origSceneStart = global.Scene_Base.prototype.start;
        global.Scene_Base.prototype.start = function() {
            _origSceneStart.call(this);
            _applyCap(this);
        };
    });

    FH.patch({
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

    FH.patch({
        id: 'gameplay.event-chase',
        phase: 'onload',
        flag: 'throttleEvents',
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

    FH.patch({
        id: 'gameplay.events',
        phase: 'onload',
        flag: 'throttleEvents',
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
            'Game_Switches.prototype.setValue'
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
            'Game_SelfSwitches.prototype.setValue',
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
            var _DEEP_PROF = !!FH.flags.deepEventProfile;
            var _evCost = {}, _evCalls = {}, _evTrig = {}, _ceCost = {}, _evTotalCalls = 0;
            global.__fhEvProf = { cost: _evCost, calls: _evCalls, trig: _evTrig, ceCost: _ceCost };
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
            // scene change, or checkFreeze()'s 100,000-command ceiling. Fear & Hunger's parallel
            // common events have no waits, so one update executes the entire list and restarts:
            // CE#41 is 2,130 commands (~28 ms) and the outfit-change family (CE#39/41/42/43/44/
            // 50/65, all gated on switch 79) is ~12,000 commands, so they are all live at once.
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
            // FH.flags.uncappedCommonEvents. Entries may be ids or names, e.g. [88] or ['DASH'].
            // Cached by array identity and length, so replacing (or push/pop-ing) the array at
            // runtime is picked up on the next frame.
            var _uncapSrc = null, _uncapLen = -1, _uncapMap = null;
            var _ceNames = null, _ceNamesSrc = null;

            function _uncapped() {
                var arr = FH.flags.uncappedCommonEvents;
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
                    else console.warn('FH: uncappedCommonEvents: no common event named ' + v);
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
                _boostFrames = +FH.flags.commonEventBoostFrames || 0;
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
            global.__fhCeBoostDuty = function() {
                var pct = _boostTotalFrames > 0 ? (100 * _boostOnFrames / _boostTotalFrames) : 0;
                _boostOnFrames = 0;
                _boostTotalFrames = 0;
                return pct;
            };

            var _capCe = !!FH.flags.capCommonEvents;
            function _updateCommonEvents(ces) {
                var nCe = ces.length;
                if (nCe === 0) return;
                var uncap = _uncapped();
                if (!_capCe) {
                    // Previous behaviour: the uncapped list at full rate, everything else at 1/16.
                    for (var j = 0; j < nCe; j++) {
                        var c0 = ces[j];
                        if (uncap[c0._commonEventId] || ((j + _vitaEvtFrame) & 15) === 0) _updCe(c0);
                    }
                    return;
                }
                // Uncapped common events run first and outside the budget (DASH by default: it is
                // short and drives movement speed, so it must not lag behind the input).
                for (var d = 0; d < nCe; d++) {
                    if (uncap[ces[d]._commonEventId]) _updCe(ces[d]);
                }
                var ms = +FH.flags.commonEventBudgetMs;
                _boostTotalFrames++;
                if (_boostFrames > 0) {
                    _boostFrames--;
                    _boostOnFrames++;
                    var boost = +FH.flags.commonEventBoostMs;
                    if (boost > ms) ms = boost;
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
            global.__fhEvProfTotalCalls = function() { var n = _evTotalCalls; _evTotalCalls = 0; return n; };
            // --- Per-event classification (avoids re-deriving it every frame) ---
            // The loop below used to read ~12 properties per event per frame just to decide what
            // to skip, which is why frame time scaled with map size rather than with the amount
            // of work actually done (24 of 328 events update per frame on Map001, but all 328
            // were inspected). The static part of that decision only changes when a page changes,
            // so it is cached on the event as _fhCls and the cheap frame-stagger test runs first.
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
            var _clsArrow = null;   // eventId -> is this the arrow_check event?
            var _clsSrc = null;     // $gameMap._events identity these arrays describe

            function _clsReset() {
                _cls = null;
                _clsBase = null;
                _clsArrow = null;
                _clsSrc = null;
            }

            function _clsEnsure(map) {
                if (_cls !== null && _clsSrc === map._events) return;
                var n = map._events.length;
                _cls = new Array(n);
                _clsBase = new Array(n);
                _clsArrow = new Array(n);
                _clsSrc = map._events;
                var evs = map.events();
                for (var i = 0; i < evs.length; i++) {
                    var ev = evs[i];
                    var id = ev._eventId;
                    var base = _classify(ev);
                    _clsBase[id] = base;
                    _cls[id] = (base < CLS_PARALLEL && !_settled(ev)) ? CLS_ACTIVE : base;
                    var evd = ev.event();
                    _clsArrow[id] = !!(evd && evd.name === 'arrow_check');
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
            if (_GC) {
                _hookPromote(_GC.prototype, 'forceMoveRoute');
                _hookPromote(_GC.prototype, 'requestBalloon');
            }
            if (_GCB) {
                _hookPromote(_GCB.prototype, 'jump');
                _hookPromote(_GCB.prototype, 'moveStraight');
                _hookPromote(_GCB.prototype, 'moveDiagonally');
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
                        // Stagger parallel map events on dense maps (every 8th frame; the
                        // arrow_check event every 2nd while dashing -- matched by name, since its
                        // event id is 34 on only a minority of maps and 148/149 on Map001).
                        var mask = dense ? ((_clsArrow[id] && shiftHeld) ? 1 : 7) : 0;
                        if (mask === 0 || ((id + f) & mask) === 0) {
                            _updEv(ev);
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

    FH.patch({
        id: 'gameplay.pathfinding',
        phase: 'onload',
        flag: 'fastPathfinding',
        kind: 'transparent',
        // setupEvents is owned by 'gameplay.map-refresh' and the three movement methods by
        // 'gameplay.events'; this patch only decorates them.
        wraps: [
            'Game_Map.prototype.setupEvents',
            'Game_CharacterBase.prototype.moveStraight',
            'Game_CharacterBase.prototype.moveDiagonally',
            'Game_CharacterBase.prototype.jump'
        ],
        patches: [
            'Game_Map.prototype.eventsXyNt',
            'Game_Character.prototype.findDirectionTo',
            'Game_Event.prototype.searchLimit',
            'Game_Event.prototype.updateChaseMovement',
            'Game_CharacterBase.prototype.setPosition',
            'Game_CharacterBase.prototype.copyPosition',
            'Game_CharacterBase.prototype.locate',
            'Game_CharacterBase.prototype.setThrough'
        ]
    }, function () {
        // --- O(1) event occupancy hash for eventsXyNt() ---
        // Vanilla eventsXyNt() filters all map events on every call, and it is called from
        // canPass() -> isCollidedWithCharacters() for *every* move attempt: the player's own
        // movement, each self-moving event, and ~2,000 times per A* search in findDirectionTo()
        // (YEP_EventChasePlayer guards). On a 328-event map that is the single biggest reason
        // Game_Player.update and event movement scale with map size.
        //
        // A persistent tile -> events hash replaces the scan. It is kept exact by updating the
        // two buckets involved whenever an event changes tile or through-ness, so it never goes
        // stale (a snapshot rebuilt per findDirectionTo(), as before, left every other caller
        // on the O(N) path and re-allocated the whole hash per search).
        if (typeof global.Game_Map === 'function' && typeof global.Game_Character === 'function') {
            var _emptyArr = [];
            var _occ = null;        // packed tile key -> array of non-through events
            var _occSrc = null;     // $gameMap._events identity the hash was built from

            function _occKey(x, y) {
                return (x & 0x3FF) | ((y & 0x3FF) << 10);
            }

            function _occBuild(map) {
                var occ = Object.create(null);
                var evs = map.events();
                for (var i = 0; i < evs.length; i++) {
                    var e = evs[i];
                    if (!e || e._through) continue;
                    var k = _occKey(e._x, e._y);
                    var b = occ[k];
                    if (b) b.push(e); else occ[k] = [e];
                }
                _occ = occ;
                _occSrc = map._events;
                return occ;
            }

            // Rebuilt whenever _events changes identity (map change, save load, event spawn).
            function _occEnsure(map) {
                var occ = _occ;
                if (occ === null || _occSrc !== map._events) occ = _occBuild(map);
                return occ;
            }

            // setupEvents() assigns a fresh _events array and *then* fills it, so a query made
            // part-way through would cache a partial hash against the final array identity.
            // Drop the hash once setup is finished instead of relying on identity alone.
            var _origOccSetupEvents = global.Game_Map.prototype.setupEvents;
            global.Game_Map.prototype.setupEvents = function() {
                _origOccSetupEvents.call(this);
                _occ = null;
                _occSrc = null;
            };

            function _occDrop(ev, x, y) {
                if (_occ === null) return;
                var b = _occ[_occKey(x, y)];
                if (!b) return;
                var i = b.indexOf(ev);
                if (i >= 0) b.splice(i, 1);
            }

            function _occAdd(ev, x, y) {
                if (_occ === null) return;
                var k = _occKey(x, y);
                var b = _occ[k];
                if (b) {
                    if (b.indexOf(ev) < 0) b.push(ev);
                } else {
                    _occ[k] = [ev];
                }
            }

            // Called by the hooks below after an event's tile or through flag changed.
            global.__fhOccMoved = function(ev, ox, oy, oThrough) {
                if (_occ === null || ev._eventId === undefined) return;
                var nThrough = !!ev._through;
                if (!oThrough) _occDrop(ev, ox, oy);
                if (!nThrough) _occAdd(ev, ev._x, ev._y);
            };

            global.Game_Map.prototype.eventsXyNt = function(x, y) {
                var occ = _occEnsure(this);
                return occ[_occKey(x, y)] || _emptyArr;
            };

            // --- Keep the hash exact: hook every writer of _x/_y/_through ---
            var CB = global.Game_CharacterBase;
            function _hookMove(name) {
                if (!CB || typeof CB.prototype[name] !== 'function') return;
                var orig = CB.prototype[name];
                CB.prototype[name] = function() {
                    if (this._eventId === undefined || _occ === null) {
                        return orig.apply(this, arguments);
                    }
                    var ox = this._x, oy = this._y, ot = !!this._through;
                    var r = orig.apply(this, arguments);
                    if (this._x !== ox || this._y !== oy || !!this._through !== ot) {
                        global.__fhOccMoved(this, ox, oy, ot);
                    }
                    return r;
                };
            }
            _hookMove('setPosition');
            _hookMove('copyPosition');
            _hookMove('locate');
            _hookMove('moveStraight');
            _hookMove('moveDiagonally');
            _hookMove('jump');
            _hookMove('setThrough');

            // Optional self-check: compares the hash against a full scan and logs any divergence.
            // Off by default; enable FH.flags.verifyOccupancy when touching the hooks above.
            if (FH.flags.verifyOccupancy) {
                var _vOrig = global.Game_Map.prototype.eventsXyNt;
                var _vCount = 0;
                global.Game_Map.prototype.eventsXyNt = function(x, y) {
                    var fast = _vOrig.call(this, x, y);
                    var slow = [];
                    var evs = this.events();
                    for (var i = 0; i < evs.length; i++) {
                        var e = evs[i];
                        if (e && e._x === x && e._y === y && !e._through) slow.push(e);
                    }
                    if (fast.length !== slow.length) {
                        if (_vCount++ < 20) {
                            console.error('FH occupancy mismatch at ' + x + ',' + y +
                                ': hash=' + fast.length + ' scan=' + slow.length +
                                ' (ids hash=' + fast.map(function(e) { return e._eventId; }).join(',') +
                                ' scan=' + slow.map(function(e) { return e._eventId; }).join(',') + ')');
                        }
                        return slow;
                    }
                    return fast;
                };
                console.log('FH: occupancy hash verification enabled (slow)');
            }

            var _origFindDir = global.Game_Character.prototype.findDirectionTo;
            global.Game_Character.prototype.findDirectionTo = function(goalX, goalY) {
                // The hash is now live, so A* needs no snapshot: it only reads positions.
                if (global.$gameMap) _occEnsure(global.$gameMap);
                return _origFindDir.call(this, goalX, goalY);
            };

            if (typeof global.Game_Event === 'function') {
                global.Game_Event.prototype.searchLimit = function() {
                    return 8;
                };
                if (global.Game_Event.prototype.updateChaseMovement) {
                    var _origChaseMove = global.Game_Event.prototype.updateChaseMovement;
                    global.Game_Event.prototype.updateChaseMovement = function() {
                        if (this._stopCount > 0 && this._chasePlayer) {
                            var direction = this.findDirectionTo(global.$gamePlayer.x, global.$gamePlayer.y);
                            if (direction > 0) {
                                this.moveStraight(direction);
                                if (!this.isMovementSucceeded()) {
                                    this._stopCount = -6;
                                }
                            } else {
                                this._stopCount = -8;
                            }
                            return;
                        }
                        return _origChaseMove.call(this);
                    };
                }
            }
        }
    });

    FH.patch({
        id: 'gameplay.plugin-disables',
        phase: 'onload',
        flag: 'pluginDisables',
        kind: 'approximation',
        patches: [
            'DataManager.processKeyConfigCommentTags',
            'Scene_Map.prototype.createDarkCover',
            'Spriteset_Map.prototype.createFogs',
            'Spriteset_Map.prototype.updateFogs',
            'Scene_Map.prototype.updateTKMfilters',
            'Scene_Battle.prototype.updateTKMfilters'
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
        // Disable VE_FogAndOverlay (Map074 draws 3 full-screen additive scrolling fog layers = ~11ms/frame)
        if (typeof global.Spriteset_Map === 'function' && global.Spriteset_Map.prototype.createFogs) {
            global.Spriteset_Map.prototype.createFogs = function() { this._fogs = []; };
            global.Spriteset_Map.prototype.updateFogs = function() {};
        }

        // Disable FilterController per-frame WebGL filter updates (native 2D renderer skips WebGL filters)
        if (typeof global.Scene_Map === 'function' && global.Scene_Map.prototype.updateTKMfilters) {
            global.Scene_Map.prototype.updateTKMfilters = function() {};
        }
        if (typeof global.Scene_Battle === 'function' && global.Scene_Battle.prototype.updateTKMfilters) {
            global.Scene_Battle.prototype.updateTKMfilters = function() {};
        }
    });
