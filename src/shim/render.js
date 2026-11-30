    // ===================================================================
    // render.js - GPU tilemap, lighting, sprite culling
    // ===================================================================

    FH.patch({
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

    FH.patch({
        id: 'render.lazy-character-sprites',
        phase: 'onload',
        flag: 'lazyCharacterSprites',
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
            this._fhLazyChars = true;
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
            if (!ss || !ss._fhLazyChars || !ss._characterSprites || !ss._tilemap) return;
            delete _missing[id];
            var sp = new global.Sprite_Character(ch);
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

    FH.patch({
        id: 'render.character-cull',
        phase: 'onload',
        flag: 'cullSprites',
        kind: 'approximation',
        patches: ['Sprite_Character.prototype.update']   // detach/attach uses Container.add/removeChild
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

            // --- Scene-graph pruning ---
            // visible = false already stops a sprite being drawn, but both
            // PIXI.Container.updateTransform and the renderer's _renderNode still walk it every
            // frame. On a 280-event map ~110 of the 155 character sprites are off screen, and
            // that traversal is most of the measured 1.7ms xform + 4.6ms walk+draw for only
            // ~16 actual draws. Detaching a culled sprite from the tilemap removes it from both
            // walks; Spriteset_Map.update iterates _characterSprites rather than the scene
            // graph, so a detached sprite still updates and can re-attach itself.
            var _prune = !!FH.flags.pruneSceneGraph;

            function _detach(sprite) {
                if (!_prune) return;
                var parent = sprite.parent;
                if (!parent) return;
                sprite._fhParent = parent;
                parent.removeChild(sprite);
            }

            function _attach(sprite) {
                if (!_prune) return;
                var parent = sprite._fhParent;
                if (!parent || sprite.parent === parent) return;
                parent.addChild(sprite);
                // Draw order comes from Tilemap._sortChildren, which the shim throttles to
                // every 8th frame; reset the counter so the newly visible sprite is sorted into
                // place on the next call rather than up to 8 frames later.
                if (parent._vitaSortTick !== undefined) parent._vitaSortTick = 0;
                if (parent._tilemap && parent._tilemap._vitaSortTick !== undefined) {
                    parent._tilemap._vitaSortTick = 0;
                }
            }
            global.Sprite_Character.prototype.update = function() {
                var ch = this._character;
                if (ch && ch._eventId !== undefined && this._vitaInited && global.$gameMap) {
                    // Already off-screen and invisible: re-test only every 4th frame, staggered
                    // by event id. The camera moves at most ~0.25 tiles/frame and the viewport
                    // test below carries a 2-tile margin, so a sprite cannot come into view
                    // unnoticed; a fresh spriteset (_vitaInited false) always takes the full path.
                    if (this._fhOffScreen && _offThrottle &&
                        ((ch._eventId + MVGraphics.frameCount) & 3) !== 0) {
                        return;
                    }
                    var map = global.$gameMap;
                    var dx = ch._realX - map._displayX;
                    var dy = ch._realY - map._displayY;
                    var noAnim = (!this._animationSprites || this._animationSprites.length === 0) && !this._balloonSprite;
                    if ((dx < -2 || dx > 19 || dy < -2 || dy > 15) && noAnim) {
                        this.visible = false;
                        if (!this._fhOffScreen) {
                            this._fhOffScreen = true;
                            _detach(this);
                        }
                        return;
                    }
                    var justAppeared = false;
                    if (this._fhOffScreen) {
                        this._fhOffScreen = false;
                        _attach(this);
                        // Take the full path this frame: visible is only restored by
                        // Sprite_Base.updateVisibility, so returning early via the stationary
                        // throttle below would leave the sprite attached but invisible for up
                        // to four frames.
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
                    if (!justAppeared && !ch.isMoving() && !ch.isJumping() && noAnim &&
                        !ch._balloonId && !ch._animationId) {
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
    });

    FH.patch({
        id: 'render.tilemap-sort',
        phase: 'onload',
        flag: 'cullSprites',
        kind: 'approximation',
        patches: ['Tilemap.prototype._sortChildren']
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
    });

    FH.patch({
        id: 'render.lighting',
        phase: 'onload',
        flag: 'gpuLighting',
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
    });

    FH.patch({
        id: 'render.tilemap',
        phase: 'onload',
        flag: 'gpuTilemap',
        kind: 'transparent',
        patches: [
            'Tilemap.prototype._createLayers',
            'Tilemap.prototype.setData',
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
            global.Tilemap.prototype.updateTransform = function() {
                this.animationFrame = Math.floor(this.animationCount / 30);
                this._sortChildren();
                PIXI.Container.prototype.updateTransform.call(this);
            };
            global.Tilemap.prototype._paintAllTiles = function() {};
            global.Tilemap.prototype._updateLayerPositions = function() {};
        }
    });

    FH.patch({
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
