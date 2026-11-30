    // ===================================================================
    // canvas.js - Canvas2D, Image, document and script loading
    // ===================================================================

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
    var _pendingImages = {};
    global.__onImageLoaded = function(reqId, id, w, h) {
        var img = _pendingImages[reqId];
        if (!img) {
            if (id > 0) __native.canvasDestroy(id);
            return;
        }
        delete _pendingImages[reqId];
        if (id > 0) {
            img._id = id;
            img._gcHandle = __native.canvasCreateHandle(id);
            img.width = w;
            img.height = h;
            img.complete = true;
            img._fire('load');
        } else {
            img._fire('error');
        }
    };

    Object.defineProperty(Image.prototype, 'src', {
        get: function() { return this._src; },
        set: function(url) {
            this._src = url;
            var self = this;
            if (!url) {
                setTimeout(function() { self._fire('error'); }, 0);
                return;
            }
            if (typeof __native.canvasLoadImageAsync === 'function') {
                var reqId = __native.canvasLoadImageAsync(url);
                if (reqId > 0) {
                    _pendingImages[reqId] = self;
                    return;
                }
            }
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

