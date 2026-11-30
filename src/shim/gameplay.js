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
            var _perfFrames = 0, _perfUpdMs = 0, _perfRenMs = 0;
            var _lastFrameMs = __native.now();
            var PROF = !!FH.flags.profile;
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
                _perfUpdMs += (t1 - t0);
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
                    console.log('Perf (' + sname + '): update=' + (_perfUpdMs / _perfFrames).toFixed(1) +
                        'ms render=' + (_perfRenMs / _perfFrames).toFixed(1) + 'ms' + waitInfo);
                    _perfFrames = 0; _perfUpdMs = 0; _perfRenMs = 0;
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
        patches: [
            'Game_Map.prototype.events',
            'Game_Event.prototype.start',
            'Game_Event.prototype.clearStartingFlag',
            'Game_Map.prototype.isAnyEventStarting',
            'Game_Map.prototype.isAnyEventStartingQuick',
            'Game_Map.prototype.updateEvents'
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
            var _DEEP_PROF = false;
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
            global.__fhEvProfTotalCalls = function() { var n = _evTotalCalls; _evTotalCalls = 0; return n; };
            global.Game_Map.prototype.updateEvents = function() {
                _vitaEvtFrame++;
                var cx = this._displayX + 8.5;
                var cy = this._displayY + 6.5;
                var events = this.events();
                var nEv = events.length;
                var dense = nEv > 20;
                var veryDense = nEv > 100;
                var shiftHeld = (typeof global.Input === 'object' && global.Input && global.Input.isPressed('shift'));
                for (var i = 0; i < nEv; i++) {
                    var ev = events[i];
                    if (!ev) continue;
                    var tr = ev._trigger;
                    if (tr === 3) {
                        _updEv(ev);
                    } else if (tr === 4) {
                        // Stagger parallel map events on dense maps (every 8th frame; arrow_check #34 every 2nd when shift held)
                        var mask = dense ? ((ev._eventId === 34 && shiftHeld) ? 1 : 7) : 0;
                        if (mask === 0 || ((ev._eventId + _vitaEvtFrame) & mask) === 0) {
                            _updEv(ev);
                        }
                    } else if (ev._realX !== ev._x || ev._realY !== ev._y || ev._jumpCount > 0 || ev._moveRouteForcing ||
                               ev._moveType !== 0 || ev._chaseRange > 0 || ev._fleeRange > 0 ||
                               ev._chasePlayer || ev._fleePlayer || ev._returnPhase) {
                        _updEv(ev);
                    } else {
                        var dx = ev._realX - cx;
                        var dy = ev._realY - cy;
                        if (dx >= -10 && dx <= 10 && dy >= -8 && dy <= 8) {
                            if (!veryDense) {
                                _updEv(ev);
                            } else {
                                // On 100+ event maps (e.g. Map 75), stagger stationary fixed props/tombs
                                var smask = ev._stepAnime ? 1 : 3;
                                if (((ev._eventId + _vitaEvtFrame) & smask) === 0) {
                                    _updEv(ev);
                                }
                            }
                        } else if (((ev._eventId + _vitaEvtFrame) & (veryDense ? 31 : 15)) === 0) {
                            _updEv(ev);
                        }
                    }
                }
                var ces = this._commonEvents;
                // Keep DASH (#88) at full rate and stagger the rest to 1/16 rate
                for (var j = 0; j < ces.length; j++) {
                    var ce = ces[j];
                    if (ce._commonEventId === 88 || ((j + _vitaEvtFrame) & 15) === 0) {
                        _updCe(ce);
                    }
                }
            };
        }
    });

    FH.patch({
        id: 'gameplay.pathfinding',
        phase: 'onload',
        flag: 'fastPathfinding',
        kind: 'transparent',
        patches: [
            'Game_Map.prototype.eventsXyNt',
            'Game_Character.prototype.findDirectionTo',
            'Game_Event.prototype.searchLimit',
            'Game_Event.prototype.updateChaseMovement'
        ]
    }, function () {
        // --- Eliminate 80ms/frame A* pathfinding stall when guards chase player (YEP_EventChasePlayer) ---
        // During findDirectionTo(), RPG Maker MV calls canPass() -> eventsXyNt() ~2,000 times, each scanning
        // all 300+ map events linearly (~600,000 checks + 2,000 array/closure allocs per step!).
        // Build a 1-shot O(1) spatial hash of non-through events for the duration of findDirectionTo(),
        // cap event A* searchLimit at 8, and add a brief cooldown if a chasing guard is blocked.
        if (typeof global.Game_Map === 'function' && typeof global.Game_Character === 'function') {
            var _emptyArr = [];
            var _fastOcc = null;
            var _fastOccMap = null;

            global.Game_Map.prototype.eventsXyNt = function(x, y) {
                if (_fastOcc && this === _fastOccMap) {
                    return _fastOcc[(x & 0x3FF) | ((y & 0x3FF) << 10)] || _emptyArr;
                }
                var evs = this.events();
                var res = null;
                for (var i = 0; i < evs.length; i++) {
                    var e = evs[i];
                    if (e._x === x && e._y === y && !e._through) {
                        if (!res) res = [e];
                        else res.push(e);
                    }
                }
                return res || _emptyArr;
            };

            var _origFindDir = global.Game_Character.prototype.findDirectionTo;
            global.Game_Character.prototype.findDirectionTo = function(goalX, goalY) {
                if (!global.$gameMap) return _origFindDir.call(this, goalX, goalY);
                var prevOcc = _fastOcc;
                var prevMap = _fastOccMap;
                var occ = Object.create(null);
                var evs = global.$gameMap.events();
                for (var i = 0; i < evs.length; i++) {
                    var e = evs[i];
                    if (e && !e._through) {
                        var k = (e._x & 0x3FF) | ((e._y & 0x3FF) << 10);
                        var bucket = occ[k];
                        if (!bucket) occ[k] = [e];
                        else bucket.push(e);
                    }
                }
                _fastOcc = occ;
                _fastOccMap = global.$gameMap;
                try {
                    return _origFindDir.call(this, goalX, goalY);
                } finally {
                    _fastOcc = prevOcc;
                    _fastOccMap = prevMap;
                }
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
