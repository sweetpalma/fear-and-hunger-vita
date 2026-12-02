    // ===================================================================
    // memory.js - scene teardown, image cache, Bitmap/Window RAM
    // ===================================================================

    var _memCfg = (typeof __native.memoryConfig === 'function') ? __native.memoryConfig() : null;
    var _GC_JS_HEAP_MB        = (_memCfg && _memCfg.gcJsHeapMB > 0)        ? _memCfg.gcJsHeapMB        : 36;
    var _GC_CANVAS_MAP_MB     = (_memCfg && _memCfg.gcCanvasMapMB > 0)     ? _memCfg.gcCanvasMapMB     : 20;
    var _GC_CANVAS_UI_MB      = (_memCfg && _memCfg.gcCanvasUiMB > 0)      ? _memCfg.gcCanvasUiMB      : 28;
    var _IMG_CACHE_KEEP       = (_memCfg && _memCfg.imageCacheKeep > 0)    ? _memCfg.imageCacheKeep    : 16;
    var _IMG_CACHE_TILESETS   = (_memCfg && _memCfg.imageCacheTilesets > 0)? _memCfg.imageCacheTilesets: 8;
    var _IMG_CACHE_LIMIT_PIX  = (_memCfg && _memCfg.imageCacheLimitPix > 0)? _memCfg.imageCacheLimitPix: 6 * 1000 * 1000;

    MV.patch({
        id: 'memory.image-cache',
        phase: 'onload',
        kind: 'transparent',
        patches: ['ImageCache.limit']
    }, function () {
            // Safe LRU ImageCache: cap from vita_config.h and rely on GC (_gcHandle -> ~CanvasHandleState)
            // to free native Canvas2D & VRAM only once no live Tilemap/Sprite references the Bitmap!
            if (typeof global.ImageCache === 'function') {
                global.ImageCache.limit = _IMG_CACHE_LIMIT_PIX;
            }
    });

    MV.patch({
        id: 'memory.scene-teardown',
        phase: 'onload',
        requires: ['SceneManager'],
        kind: 'transparent',
        patches: ['SceneManager.changeScene']
    }, function () {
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
                // Keep recent tilesets pinned so walking between rooms never reloads tilesets,
                // while keeping total Canvas2D RAM bounded on Vita.
                if (tilesetKeys.length > _IMG_CACHE_TILESETS) {
                    tilesetKeys.sort(function(a, b) { return a.touch - b.touch; });
                    for (var t = 0; t < tilesetKeys.length - _IMG_CACHE_TILESETS; t++) {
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
            // Per-phase timings have to stay inline: a wrapper cannot measure the
            // term/gc/create phases inside this replaced function. Gated so a
            // non-profiling build pays nothing for them.
            var PROF = !!MV.flags.profile;

            SceneManager.changeScene = function() {
                if (this.isSceneChanging() && !this.isCurrentSceneBusy()) {
                    var t0 = PROF ? __native.now() : 0;
                    var fromName = (this._scene && this._scene.constructor) ? this._scene.constructor.name : 'none';
                    var toName = (this._nextScene && this._nextScene.constructor) ? this._nextScene.constructor.name : 'none';
                    if (this._scene) {
                        this._scene.terminate();
                        this._scene.detachReservation();
                        this._previousClass = this._scene.constructor;
                        _destroySceneWindows(this._scene);
                    }
                    var t1 = PROF ? __native.now() : 0;
                    this._scene = this._nextScene;
                    if (this._scene) {
                        if (typeof __native.canvasUnloadCpu === 'function') {
                            __native.canvasUnloadCpu();
                        }
                        var needGc = false;
                        if (fromName !== 'none' && fromName !== 'Scene_Boot') {
                            var battleXfer = (fromName === 'Scene_Battle' || toName === 'Scene_Battle');
                            var titleReturn = (toName === 'Scene_Title' && fromName !== 'Scene_PretitleMap');
                            var mapXfer = (fromName === 'Scene_Map' && toName === 'Scene_Map');
                            var canvasLimit = mapXfer ? _GC_CANVAS_MAP_MB : _GC_CANVAS_UI_MB;
                            if (battleXfer || titleReturn || __native.memUsageMB() > _GC_JS_HEAP_MB || __native.canvasStats().mb > canvasLimit) {
                                needGc = true;
                            }
                        }
                        if (needGc) {
                            _trimImageCacheLRU(_IMG_CACHE_KEEP);
                            __native.gc();
                        }
                        var t2 = PROF ? __native.now() : 0;
                        _scProf.active = PROF;
                        _scProf.winBack = 0; _scProf.winFrame = 0; _scProf.drawText = 0; _scProf.blt = 0; _scProf.textCalls = 0;
                        this._scene.attachReservation();
                        this._scene.create();
                        _scProf.active = false;
                        var t3 = PROF ? __native.now() : 0;
                        this._nextScene = null;
                        this._sceneStarted = false;
                        this.onSceneCreate();
                        if (PROF) {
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
                    }
                    if (this._exiting) {
                        this.terminate();
                    }
                }
            };
    });

    MV.patch({
        id: 'memory.bitmap',
        phase: 'onload',
        flag: 'bitmapDedup',
        kind: 'approximation',
        patches: [
            'Bitmap.prototype.width',
            'Bitmap.prototype.height',
            'Bitmap.prototype.blur',
            'Bitmap.prototype.adjustTone',
            'Bitmap.prototype.blt',
            'Bitmap.prototype.bltImage',
            'Bitmap.prototype._createCanvas'
        ]
    }, function () {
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
    });

    MV.patch({
        id: 'memory.window-back',
        phase: 'onload',
        kind: 'transparent',
        patches: ['Window.prototype._refreshBack']
    }, function () {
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
    });
