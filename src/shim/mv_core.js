    // ===================================================================
    // mv_core.js - RPG Maker MV core hooks (Graphics, WebAudio)
    // ===================================================================

    FH.patch({
        id: 'mv.rpg-core',
        phase: 'rpgcore',
        kind: 'transparent',
        patches: [
            'Graphics.isWebGL',
            'Graphics.isFontLoaded',
            'Graphics.playVideo',
            'Graphics.isVideoPlaying',
            'Graphics._createRenderer',
            'Graphics.printError',
            'WebAudio._initialized',
            'WebAudio.canPlayOgg',
            'WebAudio.canPlayM4a',
            'WebAudio.initialize',
            'WebAudio.prototype.initialize',
            'WebAudio.prototype.isReady',
            'WebAudio.prototype.isError',
            'WebAudio.prototype.isPlaying',
            'WebAudio.prototype.play',
            'WebAudio.prototype.stop',
            'WebAudio.prototype.seek',
            'WebAudio.prototype.fadeIn',
            'WebAudio.prototype.fadeOut',
            'WebAudio.prototype.addLoadListener',
            'WebAudio.prototype.addStopListener',
            'WebAudio.prototype.volume',
            'WebAudio.prototype.pitch',
            'WebAudio.prototype.pan'
        ]
    }, function () {
        // Force Canvas tilemap path (avoids WebGL shader tilemap)
        var MVGraphics = global.Graphics;
        if (typeof MVGraphics !== 'undefined') {
            MVGraphics.isWebGL = function() { return false; };
            MVGraphics.isFontLoaded = function() { return true; };
            MVGraphics.playVideo = function(src) { console.log('Skipping video:', src); };
            MVGraphics.isVideoPlaying = function() { return false; };
            MVGraphics._createRenderer = function() {
                this._renderer = new PIXI.CanvasRenderer(this._width, this._height, { view: this._canvas });
            };
            var _origPrintError = MVGraphics.printError;
            MVGraphics.printError = function(name, message) {
                console.error('Graphics.printError:', name, message);
                if (this._upperCanvas) _origPrintError.call(this, name, message);
            };
        }

        // Native Ogg Vorbis WebAudio replacement
        if (typeof WebAudio !== 'undefined') {
            WebAudio._initialized = true;
            WebAudio.canPlayOgg = function() { return true; };
            WebAudio.canPlayM4a = function() { return false; };
            WebAudio.initialize = function() { return true; };

            WebAudio.prototype.initialize = function(url) {
                this._url = url;
                this._soundId = __native.audioLoad(url);
                this._volume = 1;
                this._pitch = 1;
                this._pan = 0;
                this._playing = false;
                this._loadListeners = [];
                this._stopListeners = [];
                this._autoPlay = false;
            };
            WebAudio.prototype.isReady = function() { return true; };
            WebAudio.prototype.isError = function() { return false; };
            WebAudio.prototype.isPlaying = function() {
                if (!this._playing) return false;
                if (this._soundId && typeof __native.audioIsPlaying === 'function') {
                    if (!__native.audioIsPlaying(this._soundId)) {
                        this._playing = false;
                    }
                }
                return this._playing;
            };
            WebAudio.prototype.play = function(loop, offset) {
                this._playing = true;
                if (this._soundId) {
                    __native.audioPlay(this._soundId, !!loop, this._volume * WebAudio._masterVolume, this._pitch, this._pan, offset || 0);
                }
            };
            WebAudio.prototype.stop = function() {
                this._playing = false;
                if (this._soundId) __native.audioStop(this._soundId);
            };
            WebAudio.prototype.seek = function() {
                return this._soundId ? __native.audioPos(this._soundId) : 0;
            };
            WebAudio.prototype.fadeIn = function() {};
            WebAudio.prototype.fadeOut = function() { this.stop(); };
            WebAudio.prototype.addLoadListener = function(fn) { if (typeof fn === 'function') fn(); };
            WebAudio.prototype.addStopListener = function(fn) { if (typeof fn === 'function') this._stopListeners.push(fn); };
            Object.defineProperty(WebAudio.prototype, 'volume', {
                get: function() { return this._volume; },
                set: function(v) {
                    this._volume = v;
                    if (this._soundId) __native.audioUpdate(this._soundId, this._volume * WebAudio._masterVolume, this._pitch, this._pan);
                }
            });
            Object.defineProperty(WebAudio.prototype, 'pitch', {
                get: function() { return this._pitch; },
                set: function(v) {
                    this._pitch = v;
                    if (this._soundId) __native.audioUpdate(this._soundId, this._volume * WebAudio._masterVolume, this._pitch, this._pan);
                }
            });
            Object.defineProperty(WebAudio.prototype, 'pan', {
                get: function() { return this._pan; },
                set: function(v) {
                    this._pan = v;
                    if (this._soundId) __native.audioUpdate(this._soundId, this._volume * WebAudio._masterVolume, this._pitch, this._pan);
                }
            });
        }
    });

    FH.patch({
        id: 'mv.graphics-late',
        phase: 'onload',
        kind: 'transparent',
        patches: ['Graphics._clearUpperCanvas']
    }, function () {
        // isFontLoaded is already stubbed by 'mv.rpg-core' in the rpgcore phase.
        var MVGraphics = global.Graphics;
        if (typeof MVGraphics !== 'undefined') {
            var _origClearUpper = MVGraphics._clearUpperCanvas;
            MVGraphics._clearUpperCanvas = function() {
                if (this._upperCanvas) _origClearUpper.call(this);
            };
        }
    });
