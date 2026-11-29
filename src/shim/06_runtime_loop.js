    // --- Frame Tick & Onload ---
    global.__triggerOnload = function() {
        // Lazy-load split Troops.json & CommonEvents.json to keep Vita RAM low (< 25 MB vs 130 MB)
        if (typeof DataManager !== 'undefined') {
            var _origLoadDataFile = DataManager.loadDataFile;
            DataManager.loadDataFile = function(name, src) {
                if (src === 'Troops.json' && __native.fileExists('data/Troops_meta.json')) {
                    var meta = JSON.parse(__native.readText('data/Troops_meta.json'));
                    var backing = new Array(meta.length);
                    backing[0] = null;
                    var cacheKeys = [];
                    var cacheMap = {};
                    global[name] = new Proxy(backing, {
                        get: function(target, prop, receiver) {
                            if (typeof prop === 'string' && /^\d+$/.test(prop)) {
                                var idx = parseInt(prop, 10);
                                if (idx <= 0 || idx >= meta.length) return null;
                                if (Object.prototype.hasOwnProperty.call(cacheMap, idx)) return cacheMap[idx];
                                var raw = __native.readText('data/troops/' + idx + '.json');
                                if (!raw) return null;
                                var obj = JSON.parse(raw);
                                cacheMap[idx] = obj;
                                cacheKeys.push(idx);
                                if (cacheKeys.length > 8) {
                                    var evict = cacheKeys.shift();
                                    delete cacheMap[evict];
                                }
                                return obj;
                            }
                            return Reflect.get(target, prop, receiver);
                        }
                    });
                    // Do NOT call DataManager.onLoad(global[name]) here: it iterates array[0..length-1],
                    // which would trigger the Proxy to synchronously read & parse all 221 troops (12.5 MB, ~6.6s)
                    // at boot even though Troops have no .note metadata!
                    return;
                }
                if (src === 'CommonEvents.json' && __native.fileExists('data/CommonEvents_meta.json')) {
                    var ceMeta = JSON.parse(__native.readText('data/CommonEvents_meta.json'));
                    var ceCacheKeys = [];
                    var ceCacheMap = {};
                    var ceArr = new Array(ceMeta.length);
                    for (var i = 0; i < ceMeta.length; i++) {
                        if (!ceMeta[i]) {
                            ceArr[i] = null;
                        } else {
                            (function(idx, stub) {
                                Object.defineProperty(stub, 'list', {
                                    enumerable: true,
                                    configurable: true,
                                    get: function() {
                                        if (Object.prototype.hasOwnProperty.call(ceCacheMap, idx)) return ceCacheMap[idx];
                                        var raw = __native.readText('data/common_events/' + idx + '.json');
                                        var lst = raw ? JSON.parse(raw) : [];
                                        ceCacheMap[idx] = lst;
                                        ceCacheKeys.push(idx);
                                        if (ceCacheKeys.length > 128) {
                                            var evict = ceCacheKeys.shift();
                                            delete ceCacheMap[evict];
                                        }
                                        return lst;
                                    }
                                });
                                ceArr[idx] = stub;
                            })(i, ceMeta[i]);
                        }
                    }
                    global[name] = ceArr;
                    // CommonEvents have no .note metadata; skip DataManager.onLoad() loop
                    return;
                }
                return _origLoadDataFile.call(this, name, src);
            };
        }

        if (typeof SceneManager !== 'undefined') {
            var _origCatch = SceneManager.catchException;
            SceneManager.catchException = function(e) {
                console.error('SceneManager.catchException:', e && e.name, e && e.message);
                if (e && e.stack) console.error(e.stack);
                try { _origCatch.call(this, e); } catch (e2) {}
            };
            // Safe LRU ImageCache: cap at 6 MPix (~24 MB) and rely on GC (_gcHandle -> ~CanvasHandleState)
            // to free native Canvas2D & VRAM only once no live Tilemap/Sprite references the Bitmap!
            if (typeof global.ImageCache === 'function') {
                global.ImageCache.limit = 6 * 1000 * 1000;
            }

            function _trimImageCacheLRU(keepCount) {
                if (typeof ImageManager === 'undefined' || !ImageManager._imageCache || !ImageManager._imageCache._items) return;
                var items = ImageManager._imageCache._items;
                var candidates = [];
                var tilesetKeys = [];
                for (var k in items) {
                    if (k.indexOf('img/system/') === -1) {
                        var it = items[k];
                        if (it && it.bitmap && (!ImageManager._imageCache._mustBeHeld || !ImageManager._imageCache._mustBeHeld(it))) {
                            if (k.indexOf('img/tilesets/') !== -1) {
                                tilesetKeys.push({ key: k, touch: it.touch || 0 });
                            } else {
                                candidates.push({ key: k, touch: it.touch || 0 });
                            }
                        }
                    }
                }
                // Keep the 8 most recent tilesets pinned so walking between rooms never reloads tilesets,
                // while keeping total Canvas2D RAM well under ~35 MB on Vita.
                if (tilesetKeys.length > 8) {
                    tilesetKeys.sort(function(a, b) { return a.touch - b.touch; });
                    for (var t = 0; t < tilesetKeys.length - 8; t++) {
                        delete items[tilesetKeys[t].key];
                    }
                }
                if (candidates.length <= keepCount) return;
                candidates.sort(function(a, b) { return a.touch - b.touch; });
                var toDrop = candidates.length - keepCount;
                for (var i = 0; i < toDrop; i++) {
                    delete items[candidates[i].key];
                }
            }

            function _destroyMutableBitmap(bmp) {
                if (!bmp) return;
                // Never destroy file-backed/cached Bitmaps (which have bmp._url)
                if (bmp._url) return;
                if (bmp.__canvas && bmp.__canvas._id) {
                    __native.canvasDestroy(bmp.__canvas._id);
                    bmp.__canvas._id = 0;
                }
            }

            function _destroySceneWindows(node) {
                if (!node) return;
                // RPG Maker MV Window instances own 3 mutable non-URL bitmaps:
                // _windowBackSprite.bitmap, _windowFrameSprite.bitmap, and contents
                if (node._isWindow) {
                    if (node._windowBackSprite) _destroyMutableBitmap(node._windowBackSprite._bitmap);
                    if (node._windowFrameSprite) _destroyMutableBitmap(node._windowFrameSprite._bitmap);
                    _destroyMutableBitmap(node._contents);
                }
                var ch = node.children;
                if (ch && ch.length) {
                    for (var i = 0; i < ch.length; i++) {
                        _destroySceneWindows(ch[i]);
                    }
                }
            }

            if (typeof global.Scene_Base === 'function') {
                // Snappier screen fades (~0.35s total instead of ~1.6s at 30 FPS)
                global.Scene_Base.prototype.fadeSpeed = function() {
                    return Math.max(6, Math.round(12 / (global._vitaSpeedScale || 1.0)));
                };
            }

            // Deterministic Scene Teardown:
            // In vanilla RPG Maker MV, SceneManager.changeScene() calls this._scene.terminate()
            // BEFORE overwriting this._scene = this._nextScene, and then immediately calls
            // this._scene.create() without running GC — meaning the old scene's 35-55 MB of
            // Window and Spriteset canvases are still alive while the new scene allocates!
            // Here we deterministically destroy outgoing Window canvases, overwrite this._scene,
            // trim ImageCache, and run __native.gc() BEFORE the new scene's create() runs!
            var _bootTransitions = 0;
            var _scProf = { active: false, winBack: 0, winFrame: 0, drawText: 0, blt: 0, textCalls: 0, changeEndMs: 0, toName: '' };
            global.__scProf = _scProf;

            SceneManager.changeScene = function() {
                if (this.isSceneChanging() && !this.isCurrentSceneBusy()) {
                    var t0 = __native.now();
                    var fromName = (this._scene && this._scene.constructor) ? this._scene.constructor.name : 'none';
                    var toName = (this._nextScene && this._nextScene.constructor) ? this._nextScene.constructor.name : 'none';
                    if (this._scene) {
                        this._scene.terminate();
                        this._scene.detachReservation();
                        this._previousClass = this._scene.constructor;
                        _destroySceneWindows(this._scene);
                    }
                    var t1 = __native.now();
                    this._scene = this._nextScene;
                    if (this._scene) {
                        var needGc = false;
                        if (fromName !== 'none' && fromName !== 'Scene_Boot') {
                            var battleXfer = (fromName === 'Scene_Battle' || toName === 'Scene_Battle');
                            var mapXfer = (fromName === 'Scene_Map' && toName === 'Scene_Map');
                            var canvasLimit = mapXfer ? 44 : 52;
                            if (battleXfer || __native.memUsageMB() > 28 || __native.canvasStats().mb > canvasLimit) {
                                needGc = true;
                            }
                        }
                        if (needGc) {
                            _trimImageCacheLRU(16);
                            __native.gc();
                        }
                        var t2 = __native.now();
                        _scProf.active = true;
                        _scProf.winBack = 0; _scProf.winFrame = 0; _scProf.drawText = 0; _scProf.blt = 0; _scProf.textCalls = 0;
                        this._scene.attachReservation();
                        this._scene.create();
                        _scProf.active = false;
                        var t3 = __native.now();
                        this._nextScene = null;
                        this._sceneStarted = false;
                        this.onSceneCreate();
                        _scProf.changeEndMs = t3;
                        _scProf.toName = toName;
                        var tag = (_bootTransitions < 4) ? '[BootProf]' : '[SceneProf]';
                        _bootTransitions++;
                        console.log(tag + ' changeScene ' + fromName + '->' + toName +
                            ': term=' + (t1 - t0).toFixed(1) + 'ms gc=' + (t2 - t1).toFixed(1) +
                            'ms create=' + (t3 - t2).toFixed(1) + 'ms' +
                            ' [winBack=' + _scProf.winBack.toFixed(1) +
                            ' winFrame=' + _scProf.winFrame.toFixed(1) +
                            ' drawText=' + _scProf.drawText.toFixed(1) + '(' + _scProf.textCalls + ')' +
                            ' blt=' + _scProf.blt.toFixed(1) + ']' +
                            ' (t=' + t3.toFixed(1) + 'ms)');
                    }
                    if (this._exiting) {
                        this.terminate();
                    }
                }
            };
            var _origGoto = SceneManager.goto;
            SceneManager.goto = function(sceneClass) {
                var cs = __native.canvasStats();
                console.log('SceneManager.goto:', sceneClass && sceneClass.name,
                    'JS heap:', __native.memUsageMB().toFixed(1), 'MB',
                    'Canvases:', cs.count, '(' + cs.mb.toFixed(1) + ' MB)');
                return _origGoto.call(this, sceneClass);
            };
            // 1 logic step per rendered frame + smooth real-time movement speed compensation + profiler
            var _perfFrames = 0, _perfUpdMs = 0, _perfRenMs = 0;
            var _lastFrameMs = __native.now();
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
        }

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
            var _vitaEventsList = null;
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

                // Cache filtered events() array (avoids allocating a 328-elem array dozens of times/frame)
                var list = [];
                var swDeps = {};
                var varDeps = {};
                for (var i = 0; i < this._events.length; i++) {
                    var ev = this._events[i];
                    if (!ev) continue;
                    list.push(ev);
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
                _vitaEventsList = list;
                _vitaSwDeps = swDeps;
                _vitaVarDeps = varDeps;
                _vitaCeSwDeps = ceSwDeps;
            };

            global.Game_Map.prototype.events = function() {
                if (this === _vitaMapRef && _vitaEventsList) return _vitaEventsList;
                return this._events.filter(function(event) { return !!event; });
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

        // LRU cache of the last 4 parsed $dataMap objects + lazy on-demand map event command lists
        if (typeof DataManager !== 'undefined' && DataManager.loadMapData) {
            var _vitaMapCache = {};
            var _vitaMapOrder = [];
            var _mapScriptCache = {};
            var _mapScriptKeys = [];
            function _attachLazyMapScripts(mapTag, mapObj) {
                if (!mapObj || !mapObj.events) return;
                for (var i = 0; i < mapObj.events.length; i++) {
                    var ev = mapObj.events[i];
                    if (!ev || !ev._lazy || !ev.pages) continue;
                    (function(evId, pages) {
                        for (var p = 0; p < pages.length; p++) {
                            (function(pageIdx, pageObj) {
                                if (!pageObj || pageObj.list !== null) return;
                                Object.defineProperty(pageObj, 'list', {
                                    enumerable: true,
                                    configurable: true,
                                    get: function() {
                                        var key = mapTag + '/' + evId;
                                        var lists = _mapScriptCache[key];
                                        if (!lists) {
                                            var raw = __native.readText('data/map_scripts/' + key + '.json');
                                            lists = raw ? JSON.parse(raw) : [];
                                            _mapScriptCache[key] = lists;
                                            _mapScriptKeys.push(key);
                                            if (_mapScriptKeys.length > 96) {
                                                var oldKey = _mapScriptKeys.shift();
                                                delete _mapScriptCache[oldKey];
                                            }
                                        }
                                        return lists[pageIdx] || [{ code: 0, indent: 0, parameters: [] }];
                                    },
                                    set: function(v) {
                                        Object.defineProperty(pageObj, 'list', {
                                            value: v, writable: true, enumerable: true, configurable: true
                                        });
                                    }
                                });
                            })(p, pages[p]);
                        }
                    })(ev.id || i, ev.pages);
                }
            }
            var _origLoadMapData = DataManager.loadMapData;
            DataManager.loadMapData = function(mapId) {
                if (mapId > 0) {
                    if (Object.prototype.hasOwnProperty.call(_vitaMapCache, mapId)) {
                        var idx = _vitaMapOrder.indexOf(mapId);
                        if (idx >= 0) _vitaMapOrder.splice(idx, 1);
                        _vitaMapOrder.push(mapId);
                        global.$dataMap = _vitaMapCache[mapId];
                        return;
                    }
                    var t0 = __native.now();
                    var mapTag = 'Map' + String(mapId).padZero(3);
                    var filename = mapTag + '.json';
                    var raw = __native.readText('data/' + filename);
                    if (raw) {
                        var obj = JSON.parse(raw);
                        _attachLazyMapScripts(mapTag, obj);
                        global.$dataMap = obj;
                        DataManager.onLoad(obj);
                        _vitaMapCache[mapId] = obj;
                        _vitaMapOrder.push(mapId);
                        if (_vitaMapOrder.length > 4) {
                            var evictId = _vitaMapOrder.shift();
                            delete _vitaMapCache[evictId];
                        }
                        var dt = __native.now() - t0;
                        if (dt > 50) {
                            console.log('MapLoad (' + filename + '): ' + dt.toFixed(0) + 'ms');
                        }
                        return;
                    }
                }
                return _origLoadMapData.call(this, mapId);
            };
        }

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

        // Unified viewport culling + 30Hz stationary throttle for Sprite_Character events
        if (typeof global.Sprite_Character === 'function') {
            var _origSprCharUpdate = global.Sprite_Character.prototype.update;
            var _sprCharTick = 0;
            global.Sprite_Character.prototype.update = function() {
                var ch = this._character;
                if (ch && ch._eventId !== undefined && this._vitaInited && global.$gameMap) {
                    var noAnim = (!this._animationSprites || this._animationSprites.length === 0) && !this._balloonSprite;
                    // Fast-skip invisible trigger/light events that have no graphic and no active balloon/animation
                    if (!ch._characterName && !ch._tileId && !this._characterName && !this._tileId &&
                        !ch._balloonId && !ch._animationId && noAnim) {
                        this.visible = false;
                        return;
                    }
                    var map = global.$gameMap;
                    var dx = ch._realX - map._displayX;
                    var dy = ch._realY - map._displayY;
                    if ((dx < -2 || dx > 19 || dy < -2 || dy > 15) && noAnim) {
                        this.visible = false;
                        return;
                    }
                    // For stationary visible events, update screen X/Y every frame (smooth scrolling)
                    // and full bitmap/frame/animation logic every 2nd frame (animated) or 4th frame (static).
                    if (!ch.isMoving() && !ch.isJumping() && noAnim && !ch._balloonId && !ch._animationId) {
                        var mask = ch._stepAnime ? 1 : 3;
                        if (((ch._eventId + (++_sprCharTick)) & mask) !== 0) {
                            if (!map.isLoopHorizontal() && !map.isLoopVertical()) {
                                var tw = map.tileWidth();
                                var th = map.tileHeight();
                                var sy = (ch._tileId > 0 || ch._isObjectCharacter) ? 0 : 6;
                                this.x = Math.round(dx * tw + tw * 0.5);
                                this.y = Math.round(dy * th + th - sy);
                            } else {
                                this.x = ch.screenX();
                                this.y = ch.screenY();
                            }
                            return;
                        }
                    }
                }
                this._vitaInited = true;
                _origSprCharUpdate.call(this);
            };
        }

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

        // Skip PC-only YEP_KeyboardConfig scan over all 316 lazy common events at boot (~9s speedup on Vita)
        if (typeof DataManager !== 'undefined' && typeof DataManager.processKeyConfigCommentTags === 'function') {
            DataManager.processKeyConfigCommentTags = function() {};
        }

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
                    _lmFlat.length = 0;

                    // 1. Player torch light
                    var pRad = (typeof global.$gameVariables.valueRadiusSave === 'function')
                        ? global.$gameVariables.valueRadiusSave() : 0;
                    if (pRad > 0) {
                        var px = (global.$gamePlayer._realX - dx + 0.5) * pw;
                        var py = (global.$gamePlayer._realY - dy + 0.5) * ph;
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
                        var lx = (ex - dx + 0.5) * pw;
                        var ly = (ey - dy + 0.5) * ph;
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
            _wrapProf('Game_Player', 'update', 'player');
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
                console.log('MapProf (inclusive ms/frame, ' + nEv + ' events, ' + calls.toFixed(0) + ' ev.update/f): ' + parts.join(' '));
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

        // Disable MrTS_DarkRoomCovers (320 extra sprites per Scene_Map) for Vita performance
        if (typeof global.Scene_Map === 'function' && global.Scene_Map.prototype.createDarkCover) {
            global.Scene_Map.prototype.createDarkCover = function() {};
        }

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
            global.Tilemap.prototype.updateTransform = function() {
                this.animationFrame = Math.floor(this.animationCount / 30);
                this._sortChildren();
                PIXI.Container.prototype.updateTransform.call(this);
            };
            global.Tilemap.prototype._paintAllTiles = function() {};
            global.Tilemap.prototype._updateLayerPositions = function() {};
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
        var MVGraphics = global.Graphics;
        if (typeof MVGraphics !== 'undefined') {
            MVGraphics.isFontLoaded = function() { return true; };
            var _origClearUpper = MVGraphics._clearUpperCanvas;
            MVGraphics._clearUpperCanvas = function() {
                if (this._upperCanvas) _origClearUpper.call(this);
            };
        }
        // Cache DataManager.loadGlobalInfo() so opening Scene_Save / Scene_Load doesn't run
        // ~1,600 ux0: stat() syscalls + 80x LZString decompressions across the 20 save slots!
        if (typeof DataManager !== 'undefined') {
            var _vitaGlobalInfoCache = undefined;
            var _origLoadGlobalInfo = DataManager.loadGlobalInfo;
            var _origSaveGlobalInfo = DataManager.saveGlobalInfo;
            DataManager.loadGlobalInfo = function() {
                if (_vitaGlobalInfoCache !== undefined) return _vitaGlobalInfoCache;
                _vitaGlobalInfoCache = _origLoadGlobalInfo.call(this);
                return _vitaGlobalInfoCache;
            };
            DataManager.saveGlobalInfo = function(info) {
                _vitaGlobalInfoCache = info;
                return _origSaveGlobalInfo.call(this, info);
            };
            if (typeof StorageManager !== 'undefined') {
                // Save directly into __native.saveDir() (ux0:data/fearandhunger/saves/) instead of www/save/,
                // with transparent read fallback to www/save/ so existing saves remain accessible.
                var _saveDirSlash = __native.saveDir() + '/';
                var _legacySaveDirSlash = __native.gameDir() + '/save/';
                StorageManager.localFileDirectoryPath = function() {
                    return _saveDirSlash;
                };
                function _saveFileName(savefileId) {
                    if (savefileId < 0) return 'config.rpgsave';
                    if (savefileId === 0) return 'global.rpgsave';
                    return 'file' + savefileId + '.rpgsave';
                }
                StorageManager.localFileExists = function(savefileId) {
                    var fs = require('fs');
                    var name = _saveFileName(savefileId);
                    if (fs.existsSync(_saveDirSlash + name)) return true;
                    return _legacySaveDirSlash !== _saveDirSlash && fs.existsSync(_legacySaveDirSlash + name);
                };
                // Write plain UTF-8 JSON for local saves, backups, and restores instead of LZString.compressToBase64():
                // LZString.compress() takes 2-5s on Vita ARM and inserts ~100,000+ dynamic keys into a plain {} object!
                // On load, transparently support both plain JSON and legacy LZString .rpgsave files.
                StorageManager.saveToLocalFile = function(savefileId, json) {
                    var fs = require('fs');
                    var dirPath = this.localFileDirectoryPath();
                    var filePath = this.localFilePath(savefileId);
                    if (!fs.existsSync(dirPath)) {
                        fs.mkdirSync(dirPath);
                    }
                    fs.writeFileSync(filePath, json);
                };
                StorageManager.backup = function(savefileId) {
                    if (!this.isLocalMode()) return;
                    var fs = require('fs');
                    var srcPath = this.localFilePath(savefileId);
                    if (!fs.existsSync(srcPath)) return;
                    var raw = fs.readFileSync(srcPath, { encoding: 'utf8' });
                    if (raw) {
                        var dirPath = this.localFileDirectoryPath();
                        if (!fs.existsSync(dirPath)) fs.mkdirSync(dirPath);
                        fs.writeFileSync(srcPath + '.bak', raw);
                    }
                };
                StorageManager.restoreBackup = function(savefileId) {
                    if (!this.isLocalMode() || !this.backupExists(savefileId)) return;
                    var fs = require('fs');
                    var filePath = this.localFilePath(savefileId);
                    var bakPath = filePath + '.bak';
                    var raw = fs.readFileSync(bakPath, { encoding: 'utf8' });
                    if (raw) fs.writeFileSync(filePath, raw);
                    fs.unlinkSync(bakPath);
                };
                StorageManager.loadFromLocalFile = function(savefileId) {
                    var fs = require('fs');
                    var name = _saveFileName(savefileId);
                    var filePath = _saveDirSlash + name;
                    if (!fs.existsSync(filePath)) {
                        if (_legacySaveDirSlash !== _saveDirSlash && fs.existsSync(_legacySaveDirSlash + name)) {
                            filePath = _legacySaveDirSlash + name;
                        } else {
                            return null;
                        }
                    }
                    var data = fs.readFileSync(filePath, { encoding: 'utf8' });
                    if (!data) return null;
                    var c0 = data.charAt(0);
                    if (c0 === '{' || c0 === '[') return data;
                    return LZString.decompressFromBase64(data);
                };
                StorageManager.loadFromLocalBackupFile = function(savefileId) {
                    var fs = require('fs');
                    var filePath = this.localFilePath(savefileId) + '.bak';
                    if (!fs.existsSync(filePath)) return null;
                    var data = fs.readFileSync(filePath, { encoding: 'utf8' });
                    if (!data) return null;
                    var c0 = data.charAt(0);
                    if (c0 === '{' || c0 === '[') return data;
                    return LZString.decompressFromBase64(data);
                };
                if (StorageManager.remove) {
                    var _origSmRemove = StorageManager.remove;
                    StorageManager.remove = function(savefileId) {
                        _vitaGlobalInfoCache = undefined;
                        return _origSmRemove.call(this, savefileId);
                    };
                }
            }
        }

        // Fast JsonEx._encode / _decode / _cleanMetadata (100% compatible with MV .rpgsave format;
        // avoids RegExp, Object.keys().forEach(), and primitive recursion across 3,500+ switches/variables!)
        if (typeof global.JsonEx === 'function' || typeof global.JsonEx === 'object') {
            var JEx = global.JsonEx;
            JEx._encode = function(value, circular, depth) {
                if (!value || typeof value !== 'object') return value;
                depth = (depth || 0) + 1;
                if (depth >= this.maxDepth) throw new Error('Object too deep');
                if (Array.isArray(value)) {
                    value['@c'] = JEx._generateId();
                    for (var i = 0, len = value.length; i < len; i++) {
                        var v = value[i];
                        if (!v || typeof v !== 'object') continue;
                        if (v['@c']) {
                            circular.push([i, value, v]);
                            value[i] = { '@r': v['@c'] };
                        } else {
                            var enc = this._encode(v, circular, depth);
                            if (Array.isArray(enc)) {
                                circular.push([i, value, enc]);
                                value[i] = { '@c': enc['@c'], '@a': enc };
                            } else {
                                value[i] = enc;
                            }
                        }
                    }
                    return value;
                }
                var ctor = value.constructor;
                var cname = (ctor && ctor.name) ? ctor.name : this._getConstructorName(value);
                if (cname === 'Date' || cname === 'RegExp') return value;
                value['@c'] = JEx._generateId();
                if (cname && cname !== 'Object') {
                    value['@'] = cname;
                }
                for (var key in value) {
                    if (!value.hasOwnProperty(key)) continue;
                    if (key.charCodeAt(0) === 64 && key.length >= 2) continue;
                    var kv = value[key];
                    if (!kv || typeof kv !== 'object') continue;
                    if (kv['@c']) {
                        circular.push([key, value, kv]);
                        value[key] = { '@r': kv['@c'] };
                    } else {
                        var kenc = this._encode(kv, circular, depth);
                        if (Array.isArray(kenc)) {
                            circular.push([key, value, kenc]);
                            value[key] = { '@c': kenc['@c'], '@a': kenc };
                        } else {
                            value[key] = kenc;
                        }
                    }
                }
                return value;
            };
            JEx._decode = function(value, circular, registry) {
                if (!value || typeof value !== 'object') return value;
                if (Array.isArray(value)) {
                    if (value['@c']) registry[value['@c']] = value;
                    for (var i = 0, len = value.length; i < len; i++) {
                        var v = value[i];
                        if (!v || typeof v !== 'object') continue;
                        if (v['@a']) {
                            var body = v['@a'];
                            body['@c'] = v['@c'];
                            v = body;
                            value[i] = v;
                        }
                        if (v['@r']) {
                            circular.push([i, value, v['@r']]);
                        }
                        value[i] = this._decode(v, circular, registry);
                    }
                    return value;
                }
                if (value['@c']) registry[value['@c']] = value;
                var cname = value['@'];
                if (cname) {
                    var constructor = global[cname];
                    if (constructor) {
                        value = this._resetPrototype(value, constructor.prototype);
                    }
                }
                for (var key in value) {
                    if (!value.hasOwnProperty(key)) continue;
                    var kv = value[key];
                    if (!kv || typeof kv !== 'object') continue;
                    if (kv['@a']) {
                        var kbody = kv['@a'];
                        kbody['@c'] = kv['@c'];
                        kv = kbody;
                        value[key] = kv;
                    }
                    if (kv['@r']) {
                        circular.push([key, value, kv['@r']]);
                    }
                    value[key] = this._decode(kv, circular, registry);
                }
                return value;
            };
            JEx._cleanMetadata = function(object) {
                if (!object || typeof object !== 'object') return;
                delete object['@'];
                delete object['@c'];
                if (Array.isArray(object)) {
                    for (var i = 0, len = object.length; i < len; i++) {
                        var v = object[i];
                        if (v && typeof v === 'object') JEx._cleanMetadata(v);
                    }
                } else {
                    for (var key in object) {
                        if (object.hasOwnProperty(key)) {
                            var kv = object[key];
                            if (kv && typeof kv === 'object') JEx._cleanMetadata(kv);
                        }
                    }
                }
            };
        }

        // Skip expensive software 816x624 Gaussian blur on menu/save background snapshots
        // and eliminate Bitmap _image -> __canvas memory duplication + getImageData/putImageData in adjustTone!
        if (typeof global.Bitmap === 'function') {
            Object.defineProperty(global.Bitmap.prototype, 'width', {
                get: function() {
                    if (this.isReady()) {
                        return this._image ? this._image.width : (this.__canvas ? this.__canvas.width : (this._defer ? 0 : 1));
                    }
                    return 0;
                },
                configurable: true
            });
            Object.defineProperty(global.Bitmap.prototype, 'height', {
                get: function() {
                    if (this.isReady()) {
                        return this._image ? this._image.height : (this.__canvas ? this.__canvas.height : (this._defer ? 0 : 1));
                    }
                    return 0;
                },
                configurable: true
            });
            if (global.Bitmap.prototype.blur) {
                global.Bitmap.prototype.blur = function() {};
            }
            if (global.Bitmap.prototype.adjustTone && typeof __native.canvasAdjustTone === 'function') {
                global.Bitmap.prototype.adjustTone = function(r, g, b) {
                    if ((r || g || b) && this.width > 0 && this.height > 0) {
                        var cid = (this.__canvas && this.__canvas._id) || (this._image && this._image._id) || 0;
                        if (cid > 0) {
                            __native.canvasAdjustTone(cid, r | 0, g | 0, b | 0);
                            this._setDirty();
                        }
                    }
                };
            }
            // In vanilla rpg_core.js, Bitmap.prototype.blt accesses source._canvas, which forces
            // source._createCanvas() to allocate a SECOND full-size RGBA8888 Canvas2D copy of source._image!
            // Passing (source.__canvas || source._image) directly avoids duplicating source images.
            if (global.Bitmap.prototype.blt) {
                global.Bitmap.prototype.blt = function(source, sx, sy, sw, sh, dx, dy, dw, dh) {
                    dw = dw || sw;
                    dh = dh || sh;
                    if (sx >= 0 && sy >= 0 && sw > 0 && sh > 0 && dw > 0 && dh > 0 &&
                        sx + sw <= source.width && sy + sh <= source.height) {
                        var srcElem = source.__canvas || source._image;
                        if (srcElem && srcElem._id) {
                            this._context.globalCompositeOperation = 'source-over';
                            this._context.drawImage(srcElem, sx, sy, sw, sh, dx, dy, dw, dh);
                            this._setDirty();
                        }
                    }
                };
            }
            if (global.Bitmap.prototype.bltImage) {
                global.Bitmap.prototype.bltImage = function(source, sx, sy, sw, sh, dx, dy, dw, dh) {
                    dw = dw || sw;
                    dh = dh || sh;
                    if (sx >= 0 && sy >= 0 && sw > 0 && sh > 0 && dw > 0 && dh > 0 &&
                        sx + sw <= source.width && sy + sh <= source.height) {
                        var srcElem = source._image || source.__canvas;
                        if (srcElem && srcElem._id) {
                            this._context.globalCompositeOperation = 'source-over';
                            this._context.drawImage(srcElem, sx, sy, sw, sh, dx, dy, dw, dh);
                            this._setDirty();
                        }
                    }
                };
            }
            // If a file-backed Bitmap ever needs a mutable __canvas (e.g. drawn onto),
            // destroy this._image's native Canvas2D immediately after copying AND set this._image = null
            // so Bitmap.width/height and blt read from this.__canvas (instead of a destroyed _image._id = 0)!
            if (global.Bitmap.prototype._createCanvas) {
                global.Bitmap.prototype._createCanvas = function(width, height) {
                    this.__canvas = this.__canvas || document.createElement('canvas');
                    this.__context = this.__canvas.getContext('2d');
                    this.__canvas.width = Math.max(width || 0, 1);
                    this.__canvas.height = Math.max(height || 0, 1);
                    if (this._image && this._image._id) {
                        var w = Math.max(this._image.width || 0, 1);
                        var h = Math.max(this._image.height || 0, 1);
                        this.__canvas.width = w;
                        this.__canvas.height = h;
                        if (this.__baseTexture) {
                            this.__baseTexture.source = this.__canvas;
                            this.__baseTexture.width = w;
                            this.__baseTexture.height = h;
                        } else {
                            this._createBaseTexture(this.__canvas);
                        }
                        this.__context.drawImage(this._image, 0, 0);
                        __native.canvasDestroy(this._image._id);
                        this._image._id = 0;
                        if (this._loadListener) this._image.removeEventListener('load', this._loadListener);
                        if (this._errorListener) this._image.removeEventListener('error', this._errorListener);
                        this._image = null;
                    }
                    this._setDirty();
                };
            }
        }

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

        // Native GPU Sprite blendColor/colorTone (replaces slow software _executeTint & _tinter Canvas2D
        // allocations in Scene_Battle; fixes white-rectangle limb flash and saves battle RAM/VRAM!)
        if (typeof global.Sprite === 'function' && global.Sprite.prototype._needsTint) {
            global.Sprite.prototype._needsTint = function() { return false; };
        }

        // --- GPU-scaled Window._refreshBack (0 bytes mutable Canvas2D RAM, ~0.1ms vs 700-3300ms!) ---
        if (typeof global.Window === 'function' && global.Window.prototype._refreshBack) {
            global.Window.prototype._refreshBack = function() {
                var m = this._margin;
                var w = this._width - m * 2;
                var h = this._height - m * 2;
                var sp = this._windowBackSprite;
                if (!sp) return;
                if (w > 0 && h > 0 && this._windowskin) {
                    sp.bitmap = this._windowskin;
                    sp.setFrame(0, 0, 96, 96);
                    sp.move(m, m);
                    sp.scale.x = w / 96;
                    sp.scale.y = h / 96;
                    var tone = this._colorTone;
                    if (tone && (tone[0] || tone[1] || tone[2])) {
                        var tr = Math.max(0, Math.min(255, 255 + tone[0]));
                        var tg = Math.max(0, Math.min(255, 255 + tone[1]));
                        var tb = Math.max(0, Math.min(255, 255 + tone[2]));
                        sp.tint = (tr << 16) | (tg << 8) | tb;
                    } else {
                        sp.tint = 0xFFFFFF;
                    }
                    sp.visible = true;
                } else {
                    sp.visible = false;
                }
            };
        }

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

        if (typeof global.onload === 'function') {
            global.onload();
        }
        _emit('load', {});
    };

    var _frameCount = 0;
    global.__tickFrame = function(nowMs) {
        _frameCount++;
        // 1. Fire due timers
        var ids = Object.keys(_timers);
        for (var i = 0; i < ids.length; i++) {
            var id = ids[i];
            var t = _timers[id];
            if (!t) continue;
            if (nowMs >= t.due) {
                if (t.interval > 0) {
                    t.due = nowMs + t.interval;
                } else {
                    delete _timers[id];
                }
                try { t.fn(); } catch (e) { console.error('Timer error:', e, e && e.stack); }
            }
        }
        // 2. Fire requestAnimationFrame callbacks
        var q = _rafQueue;
        _rafQueue = [];
        for (var j = 0; j < q.length; j++) {
            try { q[j](nowMs); } catch (e) { console.error('RAF error:', e, e && e.stack); }
        }
    };
