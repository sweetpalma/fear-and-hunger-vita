    // ===================================================================
    // debug.js - profilers and debug shortcuts (loads last: wraps the above)
    // ===================================================================

    FH.patch({
        id: 'debug.scene-logging',
        phase: 'onload',
        requires: ['SceneManager'],
        flag: 'profile',
        kind: 'transparent',
        wraps: ['SceneManager.catchException', 'SceneManager.goto']
    }, function () {
            var _origCatch = SceneManager.catchException;
            SceneManager.catchException = function(e) {
                console.error('SceneManager.catchException:', e && e.name, e && e.message);
                if (e && e.stack) console.error(e.stack);
                try { _origCatch.call(this, e); } catch (e2) {}
            };
            var _origGoto = SceneManager.goto;
            SceneManager.goto = function(sceneClass) {
                var cs = __native.canvasStats();
                console.log('SceneManager.goto:', sceneClass && sceneClass.name,
                    'JS heap:', __native.memUsageMB().toFixed(1), 'MB',
                    'Canvases:', cs.count, '(' + cs.mb.toFixed(1) + ' MB)');
                return _origGoto.call(this, sceneClass);
            };
    });

    FH.patch({
        id: 'debug.scene-map-prof',
        phase: 'onload',
        flag: 'profile',
        kind: 'transparent',
        wraps: [
            'Scene_Map.prototype.updateMain',
            'Scene_Map.prototype.updateChildren',
            'SceneManager.updateInputData',
            'SceneManager.changeScene',
            'Scene_Map.prototype.update',
            'Game_Map.prototype.refreshIfNeeded',
            'Game_Map.prototype.updateScroll',
            'Game_Map.prototype.updateParallax',
            'Game_Player.prototype.updateDashing',
            'Game_Player.prototype.moveByInput',
            'Game_Player.prototype.updateScroll',
            'Game_Player.prototype.updateNonmoving',
            'Game_Player.prototype.updateEncounterCount'
        ]
    }, function () {
        // Breakdown profiler for Scene_Map.update (find where the remaining ~74ms is spent)
        if (typeof global.Scene_Map === 'function') {
            var _smProf = { frames: 0, main: 0, children: 0 };
            var _origSmUpdateMain = global.Scene_Map.prototype.updateMain;
            global.Scene_Map.prototype.updateMain = function() {
                var t0 = __native.now();
                _origSmUpdateMain.call(this);
                _smProf.main += (__native.now() - t0);
            };
            var _origSmUpdateChildren = global.Scene_Map.prototype.updateChildren;
            global.Scene_Map.prototype.updateChildren = function() {
                var t0 = __native.now();
                _origSmUpdateChildren.call(this);
                _smProf.children += (__native.now() - t0);
                _smProf.frames++;
                if (_smProf.frames >= 60) {
                    console.log('SMProf: updateMain=' + (_smProf.main / _smProf.frames).toFixed(1) +
                        'ms updateChildren(sprites+win)=' + (_smProf.children / _smProf.frames).toFixed(1) + 'ms');
                    _smProf.frames = 0; _smProf.main = 0; _smProf.children = 0;
                }
            };
        }
        // Deep Scene_Map profiler: inclusive per-phase timings (nested phases overlap) + top costly events.
        // Output every 60 Scene_Map frames: "MapProf: ..." and "EvProf: ...".
        if (typeof global.Scene_Map === 'function' && typeof global.Game_Map === 'function') {
            var _mp = { frames: 0, t: {} };
            var _wrapProf = function(cls, name, label) {
                var c = global[cls];
                if (typeof c !== 'function' || typeof c.prototype[name] !== 'function') return;
                var orig = c.prototype[name];
                c.prototype[name] = function() {
                    var t0 = __native.now();
                    var r = orig.apply(this, arguments);
                    _mp.t[label] = (_mp.t[label] || 0) + (__native.now() - t0);
                    return r;
                };
            };
            _wrapProf('Game_Map', 'update', 'gameMap');
            _wrapProf('Game_Map', 'updateEvents', 'events+ce');
            _wrapProf('Game_Map', 'updateInterpreter', 'mapInterp');
            _wrapProf('Game_Map', 'updateVehicles', 'vehicles');
            // Splits the part of Game_Map.update that the four labels above do not cover
            // (measured at 4.1 ms on a 280-event map, previously unattributed).
            _wrapProf('Game_Map', 'refreshIfNeeded', 'mapRefresh');
            _wrapProf('Game_Map', 'updateScroll', 'mapScroll');
            _wrapProf('Game_Map', 'updateParallax', 'parallax');
            _wrapProf('Game_Player', 'update', 'player');
            // Splits Game_Player.update, which costs 2.7 ms for a single character.
            _wrapProf('Game_Player', 'updateDashing', 'plDash');
            _wrapProf('Game_Player', 'moveByInput', 'plInput');
            _wrapProf('Game_Player', 'updateScroll', 'plScroll');
            _wrapProf('Game_Player', 'updateNonmoving', 'plNonmoving');
            _wrapProf('Game_Player', 'updateEncounterCount', 'plEncounter');
            _wrapProf('Game_Screen', 'update', 'screen');
            _wrapProf('Game_Timer', 'update', 'timer');
            _wrapProf('Game_Party', 'onPlayerWalk', 'onWalk');
            _wrapProf('Game_Followers', 'update', 'followers');
            _wrapProf('Spriteset_Map', 'update', 'spriteset');
            _wrapProf('Scene_Map', 'updateScene', 'smUpdateScene');
            _wrapProf('Scene_Map', 'updateEncounter', 'encounter');
            _wrapProf('Scene_Map', 'updateCallMenu', 'callMenu');
            _wrapProf('Scene_Map', 'updateDestination', 'destination');
            _wrapProf('Scene_Base', 'update', 'sceneBase');
            _wrapProf('Scene_Map', 'update', 'sceneMapTotal');
            if (typeof SceneManager === 'object') {
                var _smUpd = SceneManager.updateInputData;
                SceneManager.updateInputData = function() {
                    var t0 = __native.now();
                    _smUpd.apply(this, arguments);
                    _mp.t.inputData = (_mp.t.inputData || 0) + (__native.now() - t0);
                };
                var _smChg = SceneManager.changeScene;
                SceneManager.changeScene = function() {
                    var t0 = __native.now();
                    var r = _smChg.apply(this, arguments);
                    _mp.t.changeScene = (_mp.t.changeScene || 0) + (__native.now() - t0);
                    return r;
                };
            }
            var _mpOrigUpdate = global.Scene_Map.prototype.update;
            global.Scene_Map.prototype.update = function() {
                _mpOrigUpdate.apply(this, arguments);
                if (++_mp.frames < 60) return;
                var n = _mp.frames, parts = [];
                for (var k in _mp.t) parts.push(k + '=' + (_mp.t[k] / n).toFixed(1));
                var nEv = ($gameMap && $gameMap.events) ? $gameMap.events().length : 0;
                var calls = (global.__fhEvProfTotalCalls ? global.__fhEvProfTotalCalls() : 0) / n;
                var boost = global.__fhCeBoostDuty ? global.__fhCeBoostDuty() : -1;
                var ceMsg = global.__fhCeMsgDuty ? global.__fhCeMsgDuty() : -1;
                console.log('MapProf (inclusive ms/frame, ' + nEv + ' events, ' + calls.toFixed(0) +
                    ' ev.update/f' + (boost >= 0 ? ', ceBoost=' + boost.toFixed(0) + '%' : '') +
                    (ceMsg > 0 ? ', ceMsg=' + ceMsg.toFixed(0) + '%' : '') + '): ' + parts.join(' '));
                var ep = global.__fhEvProf, rows = [];
                for (var id in ep.cost) rows.push([id, ep.cost[id], ep.calls[id], ep.trig[id]]);
                rows.sort(function(a, b) { return b[1] - a[1]; });
                var top = [], sumEv = 0, i;
                for (i = 0; i < rows.length; i++) sumEv += rows[i][1];
                for (i = 0; i < rows.length && i < 8; i++) {
                    var r = rows[i];
                    top.push('#' + r[0] + '(trig' + r[3] + ',' + (r[1] / n).toFixed(2) + 'ms/f,x' + r[2] + ')');
                }
                var crow = [];
                for (var cid in ep.ceCost) crow.push([cid, ep.ceCost[cid]]);
                crow.sort(function(a, b) { return b[1] - a[1]; });
                var ctop = [];
                for (i = 0; i < crow.length && i < 5; i++) ctop.push('CE#' + crow[i][0] + '(' + (crow[i][1] / n).toFixed(2) + 'ms/f)');
                console.log('EvProf: eventsTotal=' + (sumEv / n).toFixed(1) + 'ms/f top: ' + top.join(' ') + ' | ' + ctop.join(' '));
                _mp.frames = 0; _mp.t = {};
                for (var a in ep.cost) delete ep.cost[a];
                for (var b in ep.calls) delete ep.calls[b];
                for (var c2 in ep.ceCost) delete ep.ceCost[c2];
            };
        }
    });

    FH.patch({
        id: 'debug.save-hotkey',
        phase: 'onload',
        flag: 'saveHotkey',
        kind: 'transparent'
    }, function () {
        // Debug shortcut: PS Vita Select (or desktop F5, keyCode 116) opens the Save screen
        global.addEventListener('keydown', function(ev) {
            if (ev && ev.keyCode === 116 && typeof SceneManager !== 'undefined' && typeof Scene_Save === 'function') {
                var sc = SceneManager._scene;
                if (sc && ((typeof Scene_Map === 'function' && sc instanceof Scene_Map) ||
                           (typeof Scene_MenuBase === 'function' && sc instanceof Scene_MenuBase)) &&
                    !(sc instanceof Scene_Save) &&
                    !(typeof Scene_Load === 'function' && sc instanceof Scene_Load)) {
                    SceneManager.push(Scene_Save);
                }
            }
        });
    });

    FH.patch({
        id: 'debug.transition-prof',
        phase: 'onload',
        flag: 'profile',
        kind: 'transparent',
        wraps: [
            'Window.prototype._refreshBack',
            'Window.prototype._refreshFrame',
            'Bitmap.prototype.drawText',
            'Bitmap.prototype.blt',
            'Scene_Base.prototype.start'
        ]
    }, function () {
        // --- Scene Transition Sub-Profiler (Window back/frame, drawText, blt, waitToStart) ---
        if (typeof global.Window === 'function') {
            if (global.Window.prototype._refreshBack) {
                var _origWinBack = global.Window.prototype._refreshBack;
                global.Window.prototype._refreshBack = function() {
                    if (global.__scProf && global.__scProf.active) {
                        var t0 = __native.now();
                        _origWinBack.call(this);
                        global.__scProf.winBack += (__native.now() - t0);
                        return;
                    }
                    return _origWinBack.call(this);
                };
            }
            if (global.Window.prototype._refreshFrame) {
                var _origWinFrame = global.Window.prototype._refreshFrame;
                global.Window.prototype._refreshFrame = function() {
                    if (global.__scProf && global.__scProf.active) {
                        var t0 = __native.now();
                        _origWinFrame.call(this);
                        global.__scProf.winFrame += (__native.now() - t0);
                        return;
                    }
                    return _origWinFrame.call(this);
                };
            }
        }
        if (typeof global.Bitmap === 'function') {
            if (global.Bitmap.prototype.drawText) {
                var _origDrawText = global.Bitmap.prototype.drawText;
                global.Bitmap.prototype.drawText = function() {
                    if (global.__scProf && global.__scProf.active) {
                        var t0 = __native.now();
                        _origDrawText.apply(this, arguments);
                        global.__scProf.drawText += (__native.now() - t0);
                        global.__scProf.textCalls++;
                        return;
                    }
                    return _origDrawText.apply(this, arguments);
                };
            }
            if (global.Bitmap.prototype.blt) {
                var _origProfBlt = global.Bitmap.prototype.blt;
                global.Bitmap.prototype.blt = function() {
                    if (global.__scProf && global.__scProf.active) {
                        var t0 = __native.now();
                        _origProfBlt.apply(this, arguments);
                        global.__scProf.blt += (__native.now() - t0);
                        return;
                    }
                    return _origProfBlt.apply(this, arguments);
                };
            }
        }
        if (typeof global.Scene_Base === 'function') {
            var _origSbStart = global.Scene_Base.prototype.start;
            global.Scene_Base.prototype.start = function() {
                var t0 = __native.now();
                _origSbStart.call(this);
                if (global.__scProf && global.__scProf.changeEndMs > 0) {
                    var waitMs = t0 - global.__scProf.changeEndMs;
                    if (waitMs >= 20) {
                        console.log('[SceneProf] ' + global.__scProf.toName + ' readyWait=' + waitMs.toFixed(1) + 'ms');
                    }
                    global.__scProf.changeEndMs = 0;
                }
            };
        }
    });

    FH.patch({
        id: 'debug.boot-prof',
        phase: 'onload',
        flag: 'profile',
        kind: 'transparent',
        wraps: [
            'DataManager.isDatabaseLoaded',
            'Scene_Boot.prototype.start',
            'Scene_Title.prototype.start',
            'Scene_Map.prototype.start'
        ]
    }, function () {
        // --- Boot Phase Profiler (DataManager.isDatabaseLoaded, notetags, Scene_Boot -> Title) ---
        if (typeof DataManager !== 'undefined') {
            var _dmNoteProf = {};
            var _wrapNotetagFn = function(obj, fnName, label) {
                if (!obj || typeof obj[fnName] !== 'function') return;
                var orig = obj[fnName];
                obj[fnName] = function() {
                    var t0 = __native.now();
                    var res = orig.apply(this, arguments);
                    var dt = __native.now() - t0;
                    _dmNoteProf[label] = (_dmNoteProf[label] || 0) + dt;
                    return res;
                };
            };
            // Wrap all DataManager.process*Notetags / process*Tags functions dynamically
            for (var dmKey in DataManager) {
                if (typeof DataManager[dmKey] === 'function' &&
                    (dmKey.indexOf('process') === 0 || dmKey.indexOf('Notetag') !== -1 || dmKey.indexOf('notetag') !== -1)) {
                    _wrapNotetagFn(DataManager, dmKey, 'DM.' + dmKey);
                }
            }
            if (typeof global.VictorEngine === 'object' && global.VictorEngine) {
                _wrapNotetagFn(global.VictorEngine, 'loadParameters', 'VE.loadParameters');
                _wrapNotetagFn(global.VictorEngine, 'loadNotetags', 'VE.loadNotetags');
            }
            var _origIsDbLoaded = DataManager.isDatabaseLoaded;
            var _dbLoadedLogged = false;
            var _dbFirstReadyCheckMs = 0;
            DataManager.isDatabaseLoaded = function() {
                if (!_dbLoadedLogged) {
                    var t0 = __native.now();
                    if (!_dbFirstReadyCheckMs) _dbFirstReadyCheckMs = t0;
                    var ready = _origIsDbLoaded.call(this);
                    var dt = __native.now() - t0;
                    if (dt >= 25 || ready) {
                        var parts = [];
                        for (var k in _dmNoteProf) {
                            if (_dmNoteProf[k] >= 5) {
                                parts.push(k + '=' + _dmNoteProf[k].toFixed(0) + 'ms');
                            }
                        }
                        parts.sort(function(a, b) {
                            return parseFloat(b.split('=')[1]) - parseFloat(a.split('=')[1]);
                        });
                        console.log('[BootProf] isDatabaseLoaded(ready=' + !!ready + '): call=' + dt.toFixed(1) +
                            'ms (t=' + __native.now().toFixed(1) + 'ms) topNotetags=[' + parts.slice(0, 12).join(', ') + ']');
                        if (ready) _dbLoadedLogged = true;
                    }
                    return ready;
                }
                return _origIsDbLoaded.call(this);
            };
        }
        if (typeof global.Scene_Boot === 'function') {
            var _origBootStart = global.Scene_Boot.prototype.start;
            global.Scene_Boot.prototype.start = function() {
                var t0 = __native.now();
                _origBootStart.call(this);
                var t1 = __native.now();
                console.log('[BootProf] Scene_Boot.start=' + (t1 - t0).toFixed(1) + 'ms (t=' + t1.toFixed(1) + 'ms)');
            };
        }
        if (typeof global.Scene_Title === 'function') {
            var _origTitleStart = global.Scene_Title.prototype.start;
            global.Scene_Title.prototype.start = function() {
                var t0 = __native.now();
                _origTitleStart.call(this);
                var t1 = __native.now();
                global.__bootProfDone = true;
                console.log('[BootProf] Scene_Title.start=' + (t1 - t0).toFixed(1) + 'ms TOTAL_TO_TITLE=' + t1.toFixed(1) + 'ms');
            };
        }
        if (typeof global.Scene_Map === 'function') {
            var _origMapStart = global.Scene_Map.prototype.start;
            var _firstMapStartLogged = false;
            global.Scene_Map.prototype.start = function() {
                if (!_firstMapStartLogged) {
                    _firstMapStartLogged = true;
                    var t0 = __native.now();
                    _origMapStart.call(this);
                    var t1 = __native.now();
                    console.log('[BootProf] First Scene_Map.start (map=' + (global.$gameMap ? global.$gameMap.mapId() : '?') +
                        ')=' + (t1 - t0).toFixed(1) + 'ms (t=' + t1.toFixed(1) + 'ms)');
                    return;
                }
                return _origMapStart.call(this);
            };
        }
    });
