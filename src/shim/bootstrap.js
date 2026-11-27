// ============================================================================
// RPG Maker MV -> QuickJS Native Shim (macOS + PS Vita)
// ============================================================================
(function(global) {
    'use strict';

    global.window = global;
    global.self = global;
    global.innerWidth = 816;
    global.innerHeight = 624;
    global.devicePixelRatio = 1;

    // --- Legacy RegExp.$1..$9 polyfill (required by Yanfly YEP_* plugins) ---
    (function() {
        for (var i = 1; i <= 9; i++) RegExp['$' + i] = '';
        RegExp.lastMatch = '';
        RegExp.input = '';
        function _updateRegExpStatics(res) {
            var n = res.length - 1;
            if (n > 9) n = 9;
            if (n >= 1) RegExp.$1 = res[1] !== undefined ? res[1] : '';
            if (n >= 2) RegExp.$2 = res[2] !== undefined ? res[2] : '';
            if (n >= 3) RegExp.$3 = res[3] !== undefined ? res[3] : '';
            if (n >= 4) RegExp.$4 = res[4] !== undefined ? res[4] : '';
            if (n >= 5) RegExp.$5 = res[5] !== undefined ? res[5] : '';
            if (n >= 6) RegExp.$6 = res[6] !== undefined ? res[6] : '';
            if (n >= 7) RegExp.$7 = res[7] !== undefined ? res[7] : '';
            if (n >= 8) RegExp.$8 = res[8] !== undefined ? res[8] : '';
            if (n >= 9) RegExp.$9 = res[9] !== undefined ? res[9] : '';
        }
        var _origExec = RegExp.prototype.exec;
        RegExp.prototype.exec = function(str) {
            var res = _origExec.call(this, str);
            if (res && res.length > 1) _updateRegExpStatics(res);
            return res;
        };
        var _origTest = RegExp.prototype.test;
        RegExp.prototype.test = function(str) {
            var res = _origExec.call(this, str);
            if (res) {
                if (res.length > 1) _updateRegExpStatics(res);
                return true;
            }
            return false;
        };
        var _origMatch = String.prototype.match;
        String.prototype.match = function(re) {
            var res = _origMatch.call(this, re);
            if (res && res.length > 1 && re instanceof RegExp && !re.global) {
                _updateRegExpStatics(res);
            }
            return res;
        };
    })();

    // --- Console ---
    global.console = {
        log: function() { __native.log.apply(null, arguments); },
        info: function() { __native.log.apply(null, arguments); },
        warn: function() { __native.log.apply(null, ['[WARN]'].concat(Array.prototype.slice.call(arguments))); },
        error: function() { __native.error.apply(null, arguments); }
    };

    // --- Performance & Timers ---
    global.performance = { now: function() { return __native.now(); } };

    var _nextTimerId = 1;
    var _timers = {};
    var _rafQueue = [];

    global.setTimeout = function(fn, ms) {
        var id = _nextTimerId++;
        _timers[id] = { fn: fn, due: __native.now() + (ms || 0), interval: 0 };
        return id;
    };
    global.clearTimeout = function(id) { delete _timers[id]; };
    global.setInterval = function(fn, ms) {
        var id = _nextTimerId++;
        var iv = Math.max(1, ms || 16);
        _timers[id] = { fn: fn, due: __native.now() + iv, interval: iv };
        return id;
    };
    global.clearInterval = function(id) { delete _timers[id]; };
    global.requestAnimationFrame = function(cb) {
        _rafQueue.push(cb);
        return _rafQueue.length;
    };
    global.cancelAnimationFrame = function() {};

    // --- EventTarget ---
    var _listeners = {};
    global.addEventListener = function(type, fn) {
        if (!_listeners[type]) _listeners[type] = [];
        _listeners[type].push(fn);
    };
    global.removeEventListener = function(type, fn) {
        if (!_listeners[type]) return;
        _listeners[type] = _listeners[type].filter(function(f) { return f !== fn; });
    };
    function _emit(type, ev) {
        var list = _listeners[type];
        if (!list) return;
        for (var i = 0; i < list.length; i++) {
            try { list[i](ev); } catch (e) { console.error('Event ' + type + ' error:', e, e && e.stack); }
        }
    }

    global.__dispatchKey = function(isDown, keyCode) {
        _emit(isDown ? 'keydown' : 'keyup', {
            keyCode: keyCode,
            which: keyCode,
            altKey: false,
            ctrlKey: false,
            metaKey: false,
            shiftKey: keyCode === 16,
            preventDefault: function() {},
            stopPropagation: function() {}
        });
    };

    global.__dispatchPointer = function(type, x, y) {
        _emit(type, {
            pageX: x, pageY: y, clientX: x, clientY: y, button: 0,
            preventDefault: function() {}
        });
    };

    // --- Navigator & Location ---
    global.navigator = {
        userAgent: 'Mozilla/5.0 (PlayStation Vita; QuickJS-RPGMV)',
        getGamepads: function() { return []; }
    };
    global.location = { href: 'file:///index.html', pathname: '/index.html', search: '' };
    global.alert = function(msg) { console.warn('alert:', msg); };
    global.focus = function() {};
    global.close = function() {};
    global.moveBy = function() {};
    global.resizeBy = function() {};
    global.makeVideoPlayableInline = function() {};
    global.FPSMeter = function() {
        this.tickStart = function() {};
        this.tick = function() {};
        this.show = function() {};
        this.hide = function() {};
    };

    // --- localStorage (backed by save/localstorage.json) ---
    var _lsPath = __native.saveDir() + '/localstorage.json';
    var _lsData = {};
    try {
        var rawLs = __native.readText(_lsPath);
        if (rawLs) _lsData = JSON.parse(rawLs);
    } catch (e) {}
    function _flushLs() {
        try { __native.writeText(_lsPath, JSON.stringify(_lsData)); } catch (e) {}
    }
    global.localStorage = {
        getItem: function(k) { return Object.prototype.hasOwnProperty.call(_lsData, k) ? _lsData[k] : null; },
        setItem: function(k, v) { _lsData[k] = String(v); _flushLs(); },
        removeItem: function(k) { delete _lsData[k]; _flushLs(); },
        clear: function() { _lsData = {}; _flushLs(); }
    };

    // --- Minimal Node require() shim for RPG Maker MV StorageManager ---
    global.process = { versions: {}, mainModule: { filename: __native.gameDir() + '/index.html' } };
    global.require = function(mod) {
        if (mod === 'fs') {
            return {
                existsSync: function(p) { return __native.fileExists(p); },
                mkdirSync: function(p) { __native.mkdir(p); },
                readFileSync: function(p) { return __native.readText(p) || ''; },
                writeFileSync: function(p, data) { __native.writeText(p, String(data)); },
                unlinkSync: function(p) { __native.deleteFile(p); }
            };
        }
        if (mod === 'path') {
            return {
                dirname: function(p) {
                    var i = p.lastIndexOf('/');
                    return i >= 0 ? p.slice(0, i) : '.';
                },
                join: function() {
                    return Array.prototype.slice.call(arguments).join('/').replace(/\/+/g, '/');
                }
            };
        }
        if (mod === 'nw.gui') {
            var _win = {
                menu: null, x: 0, y: 0, width: 816, height: 624,
                on: function() {},
                showDevTools: function() {},
                moveBy: function() {},
                resizeBy: function() {},
                enterFullscreen: function() {},
                leaveFullscreen: function() {},
                close: function() {}
            };
            return {
                Window: { get: function() { return _win; } },
                App: { quit: function() {} }
            };
        }
        return {};
    };

    // --- XMLHttpRequest (sync/async local game_dir reader) ---
    function XMLHttpRequest() {
        this.readyState = 0;
        this.status = 0;
        this.responseText = '';
        this.response = null;
        this.responseType = '';
        this.onload = null;
        this.onerror = null;
        this._url = '';
    }
    XMLHttpRequest.prototype.open = function(method, url) {
        this._url = url;
        this.readyState = 1;
    };
    XMLHttpRequest.prototype.overrideMimeType = function() {};
    XMLHttpRequest.prototype.send = function() {
        var self = this;
        var url = this._url;
        setTimeout(function() {
            var text = __native.readText(url);
            self.readyState = 4;
            if (text !== null && text !== undefined) {
                self.status = 200;
                self.responseText = text;
                self.response = text;
                if (typeof self.onload === 'function') self.onload();
            } else {
                self.status = 404;
                if (typeof self.onerror === 'function') self.onerror();
            }
        }, 0);
    };
    global.XMLHttpRequest = XMLHttpRequest;

    // --- Canvas2D & Image ---
    function CanvasGradient(isRadial, x0, y0, r0, x1, y1, r1) {
        this._isRadial = isRadial;
        this._x0 = x0; this._y0 = y0; this._r0 = r0;
        this._x1 = x1; this._y1 = y1; this._r1 = r1;
        this._stops = [];
    }
    CanvasGradient.prototype.addColorStop = function(offset, color) {
        this._stops.push([offset, String(color)]);
    };

    function CanvasRenderingContext2D(canvas) {
        this.canvas = canvas;
        this._fillStyle = '#ffffff';
        this._strokeStyle = '#000000';
        this._globalAlpha = 1.0;
        this._lineWidth = 1.0;
        this._font = '28px GameFont';
        this._textAlign = 'left';
        this._textBaseline = 'alphabetic';
        this._globalCompositeOperation = 'source-over';
        this._pathCircle = null;
        this._pathRect = null;
        this.imageSmoothingEnabled = true;
    }

    function _defProp(proto, name, nativeKey) {
        Object.defineProperty(proto, name, {
            get: function() { return this['_' + name]; },
            set: function(v) {
                this['_' + name] = v;
                if (name === 'fillStyle' && v instanceof CanvasGradient) {
                    __native.canvasSetGradient(this.canvas._id, v._isRadial, v._x0, v._y0, v._r0, v._x1, v._y1, v._r1, v._stops);
                } else {
                    __native.canvasSetState(this.canvas._id, nativeKey || name, v);
                }
            }
        });
    }
    _defProp(CanvasRenderingContext2D.prototype, 'fillStyle');
    _defProp(CanvasRenderingContext2D.prototype, 'strokeStyle');
    _defProp(CanvasRenderingContext2D.prototype, 'globalAlpha');
    _defProp(CanvasRenderingContext2D.prototype, 'lineWidth');
    _defProp(CanvasRenderingContext2D.prototype, 'font');
    _defProp(CanvasRenderingContext2D.prototype, 'textAlign');
    _defProp(CanvasRenderingContext2D.prototype, 'textBaseline');
    _defProp(CanvasRenderingContext2D.prototype, 'globalCompositeOperation');

    CanvasRenderingContext2D.prototype.save = function() { __native.canvasSave(this.canvas._id); };
    CanvasRenderingContext2D.prototype.restore = function() { __native.canvasRestore(this.canvas._id); };
    CanvasRenderingContext2D.prototype.clearRect = function(x, y, w, h) { __native.canvasClearRect(this.canvas._id, x, y, w, h); };
    CanvasRenderingContext2D.prototype.fillRect = function(x, y, w, h) {
        if (this._fillStyle instanceof CanvasGradient) {
            var g = this._fillStyle;
            __native.canvasSetGradient(this.canvas._id, g._isRadial, g._x0, g._y0, g._r0, g._x1, g._y1, g._r1, g._stops);
        }
        __native.canvasFillRect(this.canvas._id, x, y, w, h);
    };
    CanvasRenderingContext2D.prototype.strokeRect = function(x, y, w, h) { __native.canvasStrokeRect(this.canvas._id, x, y, w, h); };
    CanvasRenderingContext2D.prototype.createLinearGradient = function(x0, y0, x1, y1) { return new CanvasGradient(false, x0, y0, 0, x1, y1, 0); };
    CanvasRenderingContext2D.prototype.createRadialGradient = function(x0, y0, r0, x1, y1, r1) { return new CanvasGradient(true, x0, y0, r0, x1, y1, r1); };
    CanvasRenderingContext2D.prototype.beginPath = function() { this._pathCircle = null; this._pathRect = null; };
    CanvasRenderingContext2D.prototype.closePath = function() {};
    CanvasRenderingContext2D.prototype.moveTo = function() {};
    CanvasRenderingContext2D.prototype.lineTo = function() {};
    CanvasRenderingContext2D.prototype.arc = function(x, y, r) { this._pathCircle = [x, y, r]; };
    CanvasRenderingContext2D.prototype.rect = function(x, y, w, h) { this._pathRect = [x, y, w, h]; };
    CanvasRenderingContext2D.prototype.clip = function() {};
    CanvasRenderingContext2D.prototype.fill = function() {
        if (this._fillStyle instanceof CanvasGradient) {
            var g = this._fillStyle;
            __native.canvasSetGradient(this.canvas._id, g._isRadial, g._x0, g._y0, g._r0, g._x1, g._y1, g._r1, g._stops);
        }
        if (this._pathCircle) {
            __native.canvasFillCircle(this.canvas._id, this._pathCircle[0], this._pathCircle[1], this._pathCircle[2]);
        } else if (this._pathRect) {
            __native.canvasFillRect(this.canvas._id, this._pathRect[0], this._pathRect[1], this._pathRect[2], this._pathRect[3]);
        }
    };
    CanvasRenderingContext2D.prototype.stroke = function() {};
    CanvasRenderingContext2D.prototype.setTransform = function() {};
    CanvasRenderingContext2D.prototype.translate = function() {};
    CanvasRenderingContext2D.prototype.scale = function() {};
    CanvasRenderingContext2D.prototype.rotate = function() {};
    CanvasRenderingContext2D.prototype.measureText = function(text) {
        return { width: __native.canvasMeasureText(this.canvas._id, String(text || '')) };
    };
    CanvasRenderingContext2D.prototype.fillText = function(text, x, y, maxWidth) {
        __native.canvasFillText(this.canvas._id, String(text || ''), x, y, maxWidth === undefined ? -1 : maxWidth);
    };
    CanvasRenderingContext2D.prototype.strokeText = function(text, x, y, maxWidth) {
        __native.canvasStrokeText(this.canvas._id, String(text || ''), x, y, maxWidth === undefined ? -1 : maxWidth);
    };
    CanvasRenderingContext2D.prototype.drawImage = function(img) {
        if (!img || !img._id) return;
        var sx = 0, sy = 0, sw = img.width, sh = img.height;
        var dx = 0, dy = 0, dw = img.width, dh = img.height;
        if (arguments.length === 3) {
            dx = arguments[1]; dy = arguments[2];
        } else if (arguments.length === 5) {
            dx = arguments[1]; dy = arguments[2]; dw = arguments[3]; dh = arguments[4];
        } else if (arguments.length >= 9) {
            sx = arguments[1]; sy = arguments[2]; sw = arguments[3]; sh = arguments[4];
            dx = arguments[5]; dy = arguments[6]; dw = arguments[7]; dh = arguments[8];
        }
        __native.canvasDrawImage(this.canvas._id, img._id, sx, sy, sw, sh, dx, dy, dw, dh);
    };
    CanvasRenderingContext2D.prototype.getImageData = function(x, y, w, h) {
        var data = __native.canvasGetImageData(this.canvas._id, x | 0, y | 0, w | 0, h | 0);
        return { width: w | 0, height: h | 0, data: data || new Uint8ClampedArray((w | 0) * (h | 0) * 4) };
    };
    CanvasRenderingContext2D.prototype.putImageData = function(imgData, x, y) {
        if (imgData && imgData.data) {
            __native.canvasPutImageData(this.canvas._id, imgData.data, x | 0, y | 0, imgData.width | 0, imgData.height | 0);
        }
    };

    function HTMLCanvasElement() {
        this._width = 1;
        this._height = 1;
        this._id = __native.canvasCreate(1, 1);
        this._gcHandle = __native.canvasCreateHandle(this._id);
        this._ctx = null;
        this.style = {};
    }
    Object.defineProperty(HTMLCanvasElement.prototype, 'width', {
        get: function() { return this._width; },
        set: function(v) {
            v = Math.max(0, v | 0);
            this._width = v;
            __native.canvasResize(this._id, this._width, this._height);
        }
    });
    Object.defineProperty(HTMLCanvasElement.prototype, 'height', {
        get: function() { return this._height; },
        set: function(v) {
            v = Math.max(0, v | 0);
            this._height = v;
            __native.canvasResize(this._id, this._width, this._height);
        }
    });
    HTMLCanvasElement.prototype.getContext = function(type) {
        if (type === '2d') {
            if (!this._ctx) this._ctx = new CanvasRenderingContext2D(this);
            return this._ctx;
        }
        return null;
    };
    HTMLCanvasElement.prototype.addEventListener = function() {};

    function Image() {
        this._src = '';
        this._id = 0;
        this.width = 0;
        this.height = 0;
        this.complete = false;
        this.onload = null;
        this.onerror = null;
        this._evListeners = {};
    }
    Image.prototype.addEventListener = function(type, fn) {
        if (!this._evListeners[type]) this._evListeners[type] = [];
        this._evListeners[type].push(fn);
    };
    Image.prototype.removeEventListener = function(type, fn) {
        if (!this._evListeners[type]) return;
        this._evListeners[type] = this._evListeners[type].filter(function(f) { return f !== fn; });
    };
    Image.prototype._fire = function(type) {
        if (type === 'load' && typeof this.onload === 'function') this.onload();
        if (type === 'error' && typeof this.onerror === 'function') this.onerror();
        var list = this._evListeners[type];
        if (list) {
            for (var i = 0; i < list.length; i++) list[i]({ target: this });
        }
    };
    Object.defineProperty(Image.prototype, 'src', {
        get: function() { return this._src; },
        set: function(url) {
            this._src = url;
            var self = this;
            setTimeout(function() {
                var info = __native.canvasLoadImage(url);
                if (info) {
                    self._id = info.id;
                    self._gcHandle = __native.canvasCreateHandle(info.id);
                    self.width = info.width;
                    self.height = info.height;
                    self.complete = true;
                    self._fire('load');
                } else {
                    self._fire('error');
                }
            }, 0);
        }
    });
    global.Image = Image;
    global.HTMLCanvasElement = HTMLCanvasElement;

    // --- Minimal DOM Document ---
    var _scripts = [];
    function _makeElem(tag) {
        if (tag === 'canvas') return new HTMLCanvasElement();
        var el = {
            tagName: tag.toUpperCase(),
            style: {},
            children: [],
            src: '',
            type: '',
            innerHTML: '',
            textContent: '',
            onload: null,
            onerror: null,
            appendChild: function(child) {
                this.children.push(child);
                if (child && child.tagName === 'SCRIPT' && child.src) {
                    _scripts.push(child);
                    var prevScript = global.document.currentScript;
                    global.document.currentScript = child;
                    if (!__native.fileExists(child.src)) {
                        if (typeof child.onerror === 'function') child.onerror({ target: child });
                    } else {
                        __native.evalScript(child.src);
                        if (typeof child.onload === 'function') child.onload({ target: child });
                    }
                    global.document.currentScript = prevScript;
                }
                return child;
            },
            removeChild: function(c) { return c; },
            getElementsByTagName: function() { return this.children; },
            addEventListener: function() {},
            removeEventListener: function() {},
            setAttribute: function() {},
            getContext: function() { return null; },
            play: function() {},
            pause: function() {},
            load: function() {},
            canPlayType: function(t) { return (t && t.indexOf('ogg') >= 0) ? 'probably' : ''; }
        };
        return el;
    }

    global.document = {
        title: 'Fear & Hunger',
        visibilityState: 'visible',
        currentScript: null,
        body: _makeElem('body'),
        head: _makeElem('head'),
        documentElement: _makeElem('html'),
        fonts: { check: function() { return true; }, load: function() { return Promise.resolve(); } },
        createElement: _makeElem,
        createTextNode: function(t) { return { textContent: t }; },
        getElementsByTagName: function(tag) {
            if (tag === 'head') return [global.document.head];
            if (tag === 'body') return [global.document.body];
            if (tag === 'script') return _scripts;
            return [];
        },
        addEventListener: global.addEventListener,
        removeEventListener: global.removeEventListener
    };

    // --- Lightweight Native PIXI v4 Scene-Graph Implementation ---
    var PIXI = {};
    PIXI.RENDERER_TYPE = { UNKNOWN: 0, WEBGL: 1, CANVAS: 2 };
    PIXI.SCALE_MODES = { LINEAR: 0, NEAREST: 1 };
    PIXI.WRAP_MODES = { CLAMP: 0, REPEAT: 1, MIRRORED_REPEAT: 2 };
    PIXI.GC_MODES = { AUTO: 0, MANUAL: 1 };
    PIXI.BLEND_MODES = { NORMAL: 0, ADD: 1, MULTIPLY: 2, SCREEN: 3 };
    PIXI.blendModes = PIXI.BLEND_MODES;
    PIXI.settings = { SCALE_MODE: 0, GC_MODE: 0 };
    PIXI.utils = { skipHello: function() {} };
    PIXI.dontSayHello = function() {};
    PIXI.glCore = { GLTexture: function() {}, VertexArrayObject: { FORCE_NATIVE: true } };

    function Point(x, y) { this.x = x || 0; this.y = y || 0; }
    Point.prototype.set = function(x, y) { this.x = x || 0; this.y = (y === undefined) ? this.x : y; };
    Point.prototype.copy = function(p) { this.x = p.x; this.y = p.y; };
    PIXI.Point = Point;
    PIXI.ObservablePoint = Point;

    function Rectangle(x, y, w, h) {
        this.x = x || 0; this.y = y || 0; this.width = w || 0; this.height = h || 0;
    }
    Rectangle.emptyRectangle = new Rectangle(0, 0, 0, 0);
    Rectangle.prototype.clone = function() { return new Rectangle(this.x, this.y, this.width, this.height); };
    PIXI.Rectangle = Rectangle;

    function BaseTexture(source) {
        this.source = source || null;
        this.width = source ? source.width : 0;
        this.height = source ? source.height : 0;
        this.hasLoaded = !!source;
        this.scaleMode = 0;
        this.mipmap = false;
    }
    BaseTexture.prototype.update = function() {
        if (this.source) {
            this.width = this.source.width;
            this.height = this.source.height;
        }
    };
    BaseTexture.prototype.destroy = function() {
        if (this.source && this.source._id) {
            __native.canvasDestroy(this.source._id);
            this.source._id = 0;
        }
        this.source = null;
    };
    PIXI.BaseTexture = BaseTexture;

    function Texture(baseTexture, frame) {
        this.baseTexture = baseTexture || new BaseTexture(null);
        this.frame = frame ? frame.clone() : new Rectangle(0, 0, this.baseTexture.width, this.baseTexture.height);
        this._frame = this.frame;
        this.orig = this.frame.clone();
        this.trim = null;
        this.valid = true;
    }
    Texture.EMPTY = new Texture(new BaseTexture(null), new Rectangle(0, 0, 0, 0));
    Texture.fromCanvas = function(canvas) { return new Texture(new BaseTexture(canvas)); };
    Texture.prototype._updateUvs = function() {};
    Texture.prototype.update = function() { this.baseTexture.update(); };
    Texture.prototype.destroy = function(destroyBase) {
        if (destroyBase && this.baseTexture) this.baseTexture.destroy();
    };
    PIXI.Texture = Texture;

    function RenderTexture(w, h) {
        var c = new HTMLCanvasElement();
        c.width = w || 1;
        c.height = h || 1;
        Texture.call(this, new BaseTexture(c));
        this.baseTexture._canvasRenderTarget = { canvas: c };
    }
    RenderTexture.prototype = Object.create(Texture.prototype);
    RenderTexture.create = function(w, h) { return new RenderTexture(w, h); };
    PIXI.RenderTexture = RenderTexture;

    function Container() {
        this.children = [];
        this.parent = null;
        this.position = new Point(0, 0);
        this.scale = new Point(1, 1);
        this.pivot = new Point(0, 0);
        this.rotation = 0;
        this.alpha = 1;
        this.visible = true;
        this.renderable = true;
        this.worldAlpha = 1;
        this.worldTransform = { identity: function() {} };
        this.filterArea = null;
        this.filters = null;
        this.mask = null;
    }
    Object.defineProperty(Container.prototype, 'x', {
        get: function() { return this.position.x; },
        set: function(v) { this.position.x = v; }
    });
    Object.defineProperty(Container.prototype, 'y', {
        get: function() { return this.position.y; },
        set: function(v) { this.position.y = v; }
    });
    Container.prototype.addChild = function(child) {
        if (!child) return child;
        if (child.parent) child.parent.removeChild(child);
        child.parent = this;
        this.children.push(child);
        return child;
    };
    Container.prototype.addChildAt = function(child, index) {
        if (!child) return child;
        if (child.parent) child.parent.removeChild(child);
        child.parent = this;
        this.children.splice(index, 0, child);
        return child;
    };
    Container.prototype.removeChild = function(child) {
        var i = this.children.indexOf(child);
        if (i >= 0) {
            this.children.splice(i, 1);
            child.parent = null;
        }
        return child;
    };
    Container.prototype.removeChildren = function(begin, end) {
        var b = begin || 0;
        var e = (end === undefined) ? this.children.length : end;
        var removed = this.children.splice(b, e - b);
        for (var i = 0; i < removed.length; i++) removed[i].parent = null;
        return removed;
    };
    Container.prototype.updateTransform = function() {
        for (var i = 0; i < this.children.length; i++) {
            var c = this.children[i];
            if (c && c.visible && typeof c.updateTransform === 'function') {
                c.updateTransform();
            }
        }
    };
    Container.prototype.renderCanvas = function() {};
    Container.prototype.renderWebGL = function() {};
    Container.prototype.on = function() { return this; };
    Container.prototype.off = function() { return this; };
    Container.prototype.emit = function() { return false; };
    Container.prototype.destroy = function() { this.children = []; };
    PIXI.Container = Container;
    PIXI.DisplayObjectContainer = Container;

    function Sprite(texture) {
        Container.call(this);
        this.texture = texture || Texture.EMPTY;
        this.anchor = new Point(0, 0);
        this.tint = 0xFFFFFF;
        this.blendMode = 0;
        this._width = 0;
        this._height = 0;
    }
    Sprite.prototype = Object.create(Container.prototype);
    Sprite.prototype.constructor = Sprite;
    Object.defineProperty(Sprite.prototype, 'width', {
        get: function() { return Math.abs(this.scale.x) * (this.texture ? this.texture.frame.width : 0); },
        set: function(v) {
            var tw = this.texture ? this.texture.frame.width : 0;
            this.scale.x = tw > 0 ? v / tw : 1;
        }
    });
    Object.defineProperty(Sprite.prototype, 'height', {
        get: function() { return Math.abs(this.scale.y) * (this.texture ? this.texture.frame.height : 0); },
        set: function(v) {
            var th = this.texture ? this.texture.frame.height : 0;
            this.scale.y = th > 0 ? v / th : 1;
        }
    });
    Sprite.prototype._renderCanvas = function() {};
    Sprite.prototype._renderWebGL = function() {};
    PIXI.Sprite = Sprite;

    // TilingSprite
    function TilingSprite(texture, width, height) {
        Sprite.call(this, texture);
        this._tileWidth = width || 100;
        this._tileHeight = height || 100;
        this.tilePosition = new Point(0, 0);
        this.tileScale = new Point(1, 1);
    }
    TilingSprite.prototype = Object.create(Sprite.prototype);
    TilingSprite.prototype.constructor = TilingSprite;
    Object.defineProperty(TilingSprite.prototype, 'width', {
        get: function() { return this._tileWidth; },
        set: function(v) { this._tileWidth = v; }
    });
    Object.defineProperty(TilingSprite.prototype, 'height', {
        get: function() { return this._tileHeight; },
        set: function(v) { this._tileHeight = v; }
    });
    PIXI.extras = { TilingSprite: TilingSprite, PictureTilingSprite: TilingSprite };

    // Graphics (for ScreenSprite, WindowLayer masks, etc.)
    function Graphics() {
        Container.call(this);
        this._shapes = [];
        this.graphicsData = [];
        this._fillColor = 0;
        this._fillAlpha = 0;
    }
    Graphics.prototype = Object.create(Container.prototype);
    Graphics.prototype.constructor = Graphics;
    Graphics.prototype.clear = function() { this._shapes = []; this.graphicsData = []; return this; };
    Graphics.prototype.beginFill = function(color, alpha) {
        this._fillColor = color || 0;
        this._fillAlpha = (alpha === undefined) ? 1 : alpha;
        return this;
    };
    Graphics.prototype.endFill = function() { return this; };
    Graphics.prototype.drawRect = function(x, y, w, h) {
        var rect = new Rectangle(x, y, w, h);
        this._shapes.push({ x: x, y: y, w: w, h: h, color: this._fillColor, alpha: this._fillAlpha });
        this.graphicsData.push({ shape: rect });
        return this;
    };
    Graphics.prototype.lineStyle = function() { return this; };
    PIXI.Graphics = Graphics;

    // Filter stubs (keeps FilterController & ToneFilter happy without WebGL shaders)
    function Filter() { this.enabled = true; this.uniforms = {}; }
    function ColorMatrixFilter() { Filter.call(this); }
    ColorMatrixFilter.prototype = Object.create(Filter.prototype);
    ColorMatrixFilter.prototype.reset = function() {};
    ColorMatrixFilter.prototype.hue = function() {};
    ColorMatrixFilter.prototype.saturate = function() {};
    ColorMatrixFilter.prototype.brightness = function() {};
    ColorMatrixFilter.prototype._loadMatrix = function() {};
    PIXI.Filter = Filter;
    PIXI.filters = {
        ColorMatrixFilter: ColorMatrixFilter,
        VoidFilter: Filter,
        BlurFilter: Filter,
        DisplacementFilter: Filter,
        NoiseFilter: Filter,
        AlphaFilter: Filter
    };

    // Minimal PIXI.tilemap stub (RPG Maker MV uses Canvas Tilemap when renderer is Canvas)
    PIXI.tilemap = {
        TileRenderer: { SCALE_MODE: 0, DO_CLEAR: true },
        CompositeRectTileLayer: Container,
        RectTileLayer: Container,
        ZLayer: Container
    };

    // Scene-graph recursive renderer -> __native.renderDraw / renderRect
    var _renderDrawCount = 0;
    function _renderNode(node, px, py, sx, sy, alpha) {
        if (!node || !node.visible) return;
        if (typeof global.Window === 'function' && node instanceof global.Window && node.openness <= 0) return;
        if (node.scale && (Math.abs(node.scale.x) < 1e-4 || Math.abs(node.scale.y) < 1e-4)) return;
        var curAlpha = alpha * (node.alpha === undefined ? 1 : node.alpha);
        if (curAlpha <= 0.001) return;

        var nx = px + (node.x || 0) * sx - (node.pivot ? node.pivot.x * sx : 0);
        var ny = py + (node.y || 0) * sy - (node.pivot ? node.pivot.y * sy : 0);
        var nsx = sx * (node.scale ? node.scale.x : 1);
        var nsy = sy * (node.scale ? node.scale.y : 1);

        // Graphics shapes (e.g. ScreenSprite fade)
        if (node instanceof Graphics && node._shapes.length > 0 && !node.isMask) {
            for (var s = 0; s < node._shapes.length; s++) {
                var sh = node._shapes[s];
                var r = (sh.color >> 16) & 0xFF;
                var g = (sh.color >> 8) & 0xFF;
                var b = sh.color & 0xFF;
                var a = Math.round(sh.alpha * curAlpha * 255);
                __native.renderRect(nx + sh.x * nsx, ny + sh.y * nsy, sh.w * nsx, sh.h * nsy, r, g, b, a);
            }
        }
        // TilingSprite
        else if (node instanceof TilingSprite && node.texture && node.texture.baseTexture && node.texture.baseTexture.source) {
            var src = node.texture.baseTexture.source;
            var fr = node.texture.frame;
            if (src._id && fr.width > 1 && fr.height > 1) {
                var tw = fr.width * (node.tileScale ? node.tileScale.x : 1) * nsx;
                var th = fr.height * (node.tileScale ? node.tileScale.y : 1) * nsy;
                if (tw >= 4 && th >= 4) {
                    var ox = ((node.tilePosition.x * nsx) % tw + tw) % tw - tw;
                    var oy = ((node.tilePosition.y * nsy) % th + th) % th - th;
                    var totalW = node._tileWidth * nsx;
                    var totalH = node._tileHeight * nsy;
                    for (var ty = oy; ty < totalH; ty += th) {
                        for (var tx = ox; tx < totalW; tx += tw) {
                            _renderDrawCount++;
                            __native.renderDraw(
                                src._id, fr.x, fr.y, fr.width, fr.height,
                                nx + tx, ny + ty, tw, th,
                                curAlpha, 0, 0, 0, node.tint || 0xFFFFFF, node.blendMode || 0
                            );
                        }
                    }
                }
            }
        }
        // Regular Sprite
        else if (node instanceof Sprite && node.texture && node.texture.baseTexture && node.texture.baseTexture.source) {
            var src2 = node.texture.baseTexture.source;
            var fr2 = node.texture.frame;
            if (src2._id && fr2.width > 0 && fr2.height > 0) {
                var dw = fr2.width * nsx;
                var dh = fr2.height * nsy;
                var ax = (node.anchor ? node.anchor.x : 0) * dw;
                var ay = (node.anchor ? node.anchor.y : 0) * dh;
                var rx = nx - ax;
                var ry = ny - ay;
                // Viewport culling (skip completely off-screen sprites)
                var absW = dw < 0 ? -dw : dw;
                var absH = dh < 0 ? -dh : dh;
                if (rx + absW >= -64 && rx <= 880 && ry + absH >= -64 && ry <= 688) {
                    _renderDrawCount++;
                    __native.renderDraw(
                        src2._id, fr2.x, fr2.y, fr2.width, fr2.height,
                        rx, ry, dw, dh,
                        curAlpha, node.rotation || 0, ax, ay,
                        node.tint === undefined ? 0xFFFFFF : node.tint,
                        node.blendMode || 0
                    );
                }
            }
        }

        var children = node.children;
        if (children && children.length > 0) {
            for (var i = 0; i < children.length; i++) {
                _renderNode(children[i], nx, ny, nsx, nsy, curAlpha);
            }
        }
    }

    function NativeRenderer(width, height, options) {
        this.type = PIXI.RENDERER_TYPE.CANVAS;
        this.width = width || 816;
        this.height = height || 624;
        this.view = (options && options.view) || new HTMLCanvasElement();
        this.plugins = { tilemap: { tileAnim: [0, 0] } };
        this.textureGC = { maxIdle: 3600, run: function() {} };
    }
    NativeRenderer.prototype.resize = function(w, h) { this.width = w; this.height = h; };
    var _renProf = { frames: 0, xform: 0, begin: 0, walk: 0, end: 0, draws: 0 };
    NativeRenderer.prototype.render = function(stage, renderTexture) {
        if (renderTexture) return; // offscreen snapshot skipped for now
        var t0 = __native.now();
        if (stage && typeof stage.updateTransform === 'function') {
            stage.updateTransform();
        }
        var t1 = __native.now();
        __native.renderBegin();
        var t2 = __native.now();
        _renderDrawCount = 0;
        _renderNode(stage, 0, 0, 1, 1, 1);
        var t3 = __native.now();
        __native.renderEnd();
        var t4 = __native.now();
        _renProf.xform += (t1 - t0);
        _renProf.begin += (t2 - t1);
        _renProf.walk += (t3 - t2);
        _renProf.end += (t4 - t3);
        _renProf.draws += _renderDrawCount;
        _renProf.frames++;
        if (_renProf.frames >= 60) {
            var n = _renProf.frames;
            console.log('RenProf: xform=' + (_renProf.xform / n).toFixed(1) +
                'ms begin=' + (_renProf.begin / n).toFixed(1) +
                'ms walk+draw=' + (_renProf.walk / n).toFixed(1) +
                'ms present=' + (_renProf.end / n).toFixed(1) +
                'ms draws/f=' + Math.round(_renProf.draws / n));
            _renProf.frames = 0; _renProf.xform = 0; _renProf.begin = 0; _renProf.walk = 0; _renProf.end = 0; _renProf.draws = 0;
        }
    };
    PIXI.CanvasRenderer = NativeRenderer;
    PIXI.WebGLRenderer = NativeRenderer;
    PIXI.autoDetectRenderer = function(w, h, opts) { return new NativeRenderer(w, h, opts); };

    global.PIXI = PIXI;

    // --- Hook RPG Maker MV's WebAudio after rpg_core.js loads ---
    global.__patchRpgCore = function() {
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
            WebAudio.prototype.isPlaying = function() { return this._playing; };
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
    };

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
                    DataManager.onLoad(global[name]);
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
                    DataManager.onLoad(global[name]);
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
            // Cap ImageCache to 4 MPix (~16 MB) on Vita and free both _baseTexture & _image canvases
            if (typeof global.ImageCache === 'function') {
                global.ImageCache.limit = 4 * 1000 * 1000;
            }
            function _evictNonSystemBitmaps() {
                if (typeof ImageManager !== 'undefined' && ImageManager._imageCache && ImageManager._imageCache._items) {
                    var items = ImageManager._imageCache._items;
                    for (var k in items) {
                        if (k.indexOf('img/system/') === -1) {
                            var bmp = items[k] && items[k].bitmap;
                            if (bmp) {
                                try {
                                    if (bmp.__baseTexture) bmp.__baseTexture.destroy();
                                    if (bmp._image && bmp._image._id) {
                                        __native.canvasDestroy(bmp._image._id);
                                        bmp._image._id = 0;
                                    }
                                    if (bmp.__canvas && bmp.__canvas._id) {
                                        __native.canvasDestroy(bmp.__canvas._id);
                                        bmp.__canvas._id = 0;
                                    }
                                } catch (e) {}
                            }
                            delete items[k];
                        }
                    }
                }
            }
            if (typeof global.Scene_Base === 'function' && global.Scene_Base.prototype.terminate) {
                var _origTerminate = global.Scene_Base.prototype.terminate;
                global.Scene_Base.prototype.terminate = function() {
                    _origTerminate.call(this);
                    _evictNonSystemBitmaps();
                    __native.gc();
                };
            }
            var _origGoto = SceneManager.goto;
            SceneManager.goto = function(sceneClass) {
                _evictNonSystemBitmaps();
                __native.gc();
                var cs = __native.canvasStats();
                console.log('SceneManager.goto:', sceneClass && sceneClass.name,
                    'JS heap:', __native.memUsageMB().toFixed(1), 'MB',
                    'Canvases:', cs.count, '(' + cs.mb.toFixed(1) + ' MB)');
                return _origGoto.call(this, sceneClass);
            };
            // Replace TDDP_FluidTimestep's 15x catch-up loop with 1 logic step per rendered frame
            // and track update vs render milliseconds for Vita profiling.
            var _perfFrames = 0, _perfUpdMs = 0, _perfRenMs = 0;
            SceneManager.updateMain = function() {
                var t0 = __native.now();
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
                    console.log('Perf (' + sname + '): update=' + (_perfUpdMs / _perfFrames).toFixed(1) +
                        'ms render=' + (_perfRenMs / _perfFrames).toFixed(1) + 'ms');
                    _perfFrames = 0; _perfUpdMs = 0; _perfRenMs = 0;
                }
                this.requestUpdate();
            };
        }

        // --- Eliminate 73ms/frame Game_Map.refresh() storm on dense maps (Map001: 328 events) ---
        // 1) Skip onChange/requestRefresh when a switch/variable is written with the SAME value.
        // 2) Track which switchIds/variableIds changed and only refresh dependent events!
        if (typeof global.Game_Switches === 'function' && typeof global.Game_Variables === 'function' && typeof global.Game_Map === 'function') {
            var _dirtySwitches = [];
            var _dirtyVars = [];
            var _forceFullRefresh = true;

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
                this._vitaEventsList = list;
                this._vitaSwDeps = swDeps;
                this._vitaVarDeps = varDeps;
                this._vitaCeSwDeps = ceSwDeps;
            };

            global.Game_Map.prototype.events = function() {
                if (this._vitaEventsList) return this._vitaEventsList;
                return this._events.filter(function(event) { return !!event; });
            };

            var _origMapRefresh = global.Game_Map.prototype.refresh;
            global.Game_Map.prototype.refresh = function() {
                if (_forceFullRefresh || !this._vitaSwDeps) {
                    _forceFullRefresh = false;
                    _dirtySwitches.length = 0;
                    _dirtyVars.length = 0;
                    return _origMapRefresh.call(this);
                }
                var refreshedAny = false;
                for (var i = 0; i < _dirtySwitches.length; i++) {
                    var sid = _dirtySwitches[i];
                    var evs = this._vitaSwDeps[sid];
                    if (evs) {
                        for (var k = 0; k < evs.length; k++) { evs[k].refresh(); refreshedAny = true; }
                    }
                    var ces = this._vitaCeSwDeps[sid];
                    if (ces) {
                        for (var m = 0; m < ces.length; m++) ces[m].refresh();
                    }
                }
                for (var j = 0; j < _dirtyVars.length; j++) {
                    var vid = _dirtyVars[j];
                    var vevs = this._vitaVarDeps[vid];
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

        // Fast-path empty Sprite_Picture updates (RPG Maker MV creates 100 Sprite_Picture objects per map!)
        if (typeof global.Sprite_Picture === 'function') {
            var _origSprPicUpdate = global.Sprite_Picture.prototype.update;
            global.Sprite_Picture.prototype.update = function() {
                var pic = (typeof $gameScreen !== 'undefined' && $gameScreen) ? $gameScreen.picture(this._pictureId) : null;
                if (!pic && !this.visible) return;
                _origSprPicUpdate.call(this);
            };
        }

        // Tighter viewport culling + 30Hz animation throttle for idle Sprite_Character events
        if (typeof global.Sprite_Character === 'function') {
            var _origSprCharUpdate = global.Sprite_Character.prototype.update;
            var _sprCharTick = 0;
            global.Sprite_Character.prototype.update = function() {
                var ch = this._character;
                if (ch && ch instanceof global.Game_Event && this._vitaInited && typeof $gameMap !== 'undefined' && $gameMap) {
                    var cx = $gameMap._displayX + 8.5;
                    var cy = $gameMap._displayY + 6.5;
                    var dx = ch._realX - cx;
                    var dy = ch._realY - cy;
                    if (dx < -10 || dx > 10 || dy < -8 || dy > 8) {
                        this.visible = false;
                        return;
                    }
                    // For stationary visible events, update screen X/Y every frame (smooth scrolling)
                    // and full bitmap/frame/animation logic every 2nd frame.
                    if (!ch.isMoving() && !ch.isJumping() && ((ch._eventId + (++_sprCharTick)) & 1) === 0) {
                        this.x = ch.screenX();
                        this.y = ch.screenY();
                        return;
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

        // Distance-based throttling + detailed profiling for Game_Map.updateEvents
        if (typeof global.Game_Map === 'function') {
            var _vitaEvtFrame = 0;
            var _evProf = { frames: 0, par: 0, near: 0, ce: 0, parCount: 0, nearCount: 0, topId: 0, topMs: 0 };
            global.Game_Map.prototype.updateEvents = function() {
                _vitaEvtFrame++;
                var cx = this._displayX + 8.5;
                var cy = this._displayY + 6.5;
                var events = this.events();
                var tPar = 0, tNear = 0, parCnt = 0, nearCnt = 0;
                for (var i = 0; i < events.length; i++) {
                    var ev = events[i];
                    if (!ev) continue;
                    var tr = ev._trigger;
                    if (tr === 3) {
                        var ts = __native.now();
                        ev.update();
                        var dt = __native.now() - ts;
                        tPar += dt;
                        parCnt++;
                        if (dt > _evProf.topMs) { _evProf.topMs = dt; _evProf.topId = ev._eventId; }
                    } else if (tr === 4) {
                        // Throttle parallel map events on dense maps to every 4th frame (staggered)
                        if (events.length <= 20 || ((ev._eventId + _vitaEvtFrame) & 3) === 0) {
                            var tsP = __native.now();
                            ev.update();
                            var dtP = __native.now() - tsP;
                            tPar += dtP;
                            parCnt++;
                            if (dtP > _evProf.topMs) { _evProf.topMs = dtP; _evProf.topId = ev._eventId; }
                        }
                    } else if (ev.isMoving() || ev.isJumping()) {
                        var ts2 = __native.now();
                        ev.update();
                        tNear += (__native.now() - ts2);
                        nearCnt++;
                    } else {
                        var dx = ev._realX - cx;
                        var dy = ev._realY - cy;
                        if ((dx >= -11 && dx <= 11 && dy >= -9 && dy <= 9) || ((ev._eventId + _vitaEvtFrame) & 15) === 0) {
                            var ts3 = __native.now();
                            ev.update();
                            tNear += (__native.now() - ts3);
                            nearCnt++;
                        }
                    }
                }
                var tCe0 = __native.now();
                var ces = this._commonEvents;
                // Fear & Hunger runs ~45 parallel common events (outfit checks, hunger, fear, etc.).
                // Keep DASH (#88) at full rate and stagger the rest to 1/16 rate so Vita stays smooth.
                for (var j = 0; j < ces.length; j++) {
                    var ce = ces[j];
                    if (ce._commonEventId === 88 || ((j + _vitaEvtFrame) & 15) === 0) {
                        ce.update();
                    }
                }
                var tCe = __native.now() - tCe0;

                _evProf.par += tPar;
                _evProf.near += tNear;
                _evProf.ce += tCe;
                _evProf.parCount = parCnt;
                _evProf.nearCount = nearCnt;
                _evProf.frames++;
                if (_evProf.frames >= 60) {
                    var n = _evProf.frames;
                    console.log('MapProf (map=' + this._mapId + ' totalEv=' + events.length +
                        ' par=' + _evProf.parCount + ' near=' + _evProf.nearCount + '):' +
                        ' par=' + (_evProf.par / n).toFixed(1) + 'ms' +
                        ' near=' + (_evProf.near / n).toFixed(1) + 'ms' +
                        ' ce=' + (_evProf.ce / n).toFixed(1) + 'ms' +
                        ' slowestParEv=#' + _evProf.topId + '(' + _evProf.topMs.toFixed(1) + 'ms)');
                    _evProf.frames = 0; _evProf.par = 0; _evProf.near = 0; _evProf.ce = 0; _evProf.topMs = 0; _evProf.topId = 0;
                }
            };
        }

        // Skip PC-only YEP_KeyboardConfig scan over all 316 lazy common events at boot (~9s speedup on Vita)
        if (typeof DataManager !== 'undefined' && typeof DataManager.processKeyConfigCommentTags === 'function') {
            DataManager.processKeyConfigCommentTags = function() {};
        }

        // Temporarily disable TerraxLighting 866x630 software lightmask rendering on Vita
        // (keeps all TerraxLighting plugin commands/variables intact so map events never break).
        if (typeof global.Spriteset_Map === 'function' && global.Spriteset_Map.prototype.createLightmask) {
            global.Spriteset_Map.prototype.createLightmask = function() {
                this._lightmask = new PIXI.Container();
                this._lightmask.visible = false;
                this._lightmask.update = function() {};
            };
            console.log('TerraxLighting lightmask rendering disabled');
        }

        // Keep ImageCache tight on Vita (4 MPix = ~16 MB instead of 40 MB)
        if (typeof ImageCache !== 'undefined') {
            ImageCache.limit = 4 * 1000 * 1000;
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

        // Disable MrTS_DarkRoomCovers (320 extra sprites per Scene_Map) for Vita performance
        if (typeof global.Scene_Map === 'function' && global.Scene_Map.prototype.createDarkCover) {
            global.Scene_Map.prototype.createDarkCover = function() {};
        }

        // Disable VE_FogAndOverlay (Map074 draws 3 full-screen additive scrolling fog layers = ~11ms/frame)
        if (typeof global.Spriteset_Map === 'function' && global.Spriteset_Map.prototype.createFogs) {
            global.Spriteset_Map.prototype.createFogs = function() { this._fogs = []; };
            global.Spriteset_Map.prototype.updateFogs = function() {};
        }
        var MVGraphics = global.Graphics;
        if (typeof MVGraphics !== 'undefined') {
            MVGraphics.isFontLoaded = function() { return true; };
            var _origClearUpper = MVGraphics._clearUpperCanvas;
            MVGraphics._clearUpperCanvas = function() {
                if (this._upperCanvas) _origClearUpper.call(this);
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
})(globalThis);
