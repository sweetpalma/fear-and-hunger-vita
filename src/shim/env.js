    // ===================================================================
    // env.js - browser globals, timers, input, require, XHR, native entry points
    // ===================================================================

    global.window = global;
    global.self = global;
    global.innerWidth = 816;
    global.innerHeight = 624;
    global.devicePixelRatio = 1;

    // --- Fast-path global.eval for literal plugin params ('true', 'false', numbers) ---
    // Avoids invoking Hermes's JS parser/compiler (~3.8ms/call on Vita) for 139+ Yanfly/Olivia param evals.
    var _origEval = global.eval;
    global.eval = function(code) {
        if (typeof code !== 'string') return code;
        var t = code.trim();
        if (t === 'true') return true;
        if (t === 'false') return false;
        if (t === '' || t === 'undefined') return undefined;
        if (t === 'null') return null;
        var n = +t;
        if (n === n) return n;
        return _origEval(code);
    };

    // --- Compiled Function Cache (avoids re-parsing/compiling event scripts & formulas every frame) ---
    var _mvFnCache = Object.create(null);
    var _mvFnCount = 0;
    global.__mvFn = function(paramsKey, body) {
        var key = paramsKey + '\0' + body;
        var fn = _mvFnCache[key];
        if (fn) return fn;
        if (_mvFnCount >= 2048) {
            _mvFnCache = Object.create(null);
            _mvFnCount = 0;
        }
        fn = paramsKey ? new Function(paramsKey, body) : new Function(body);
        _mvFnCache[key] = fn;
        _mvFnCount++;
        return fn;
    };


    // --- Console ---
    global.console = {
        log: function() { __native.log.apply(null, arguments); },
        info: function() { __native.log.apply(null, arguments); },
        warn: function() { __native.log.apply(null, ['[WARN]'].concat(Array.prototype.slice.call(arguments))); },
        error: function() { __native.error.apply(null, arguments); }
    };

    // --- Performance & Timers ---
    global.performance = { now: function() { return __native.now(); } };

    // One cap for the whole run, set here rather than per scene: gameplay.speed-scale and
    // gameplay.ui-speed-scale compensate the frame-timed movement, UI and animation timers
    // from real frame delta, so there is no longer a scene that needs exempting.
    if (typeof __native.setFrameCap === 'function') {
        __native.setFrameCap(+MV.flags.frameCap || 0);
    }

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
            var t0 = __native.now();
            var text = __native.readText(url);
            var t1 = __native.now();
            self.readyState = 4;
            if (text !== null && text !== undefined) {
                self.status = 200;
                self.responseText = text;
                self.response = text;
                if (typeof self.onload === 'function') self.onload();
                var t2 = __native.now();
                if ((t2 - t0) >= 15 || !global.__bootProfDone) {
                    console.log('[BootProf] XHR ' + url + ': read=' + (t1 - t0).toFixed(1) +
                        'ms parse+onLoad=' + (t2 - t1).toFixed(1) + 'ms (' + Math.round(text.length / 1024) + 'KB)');
                }
            } else {
                self.status = 404;
                if (typeof self.onerror === 'function') self.onerror();
            }
        }, 0);
    };
    global.XMLHttpRequest = XMLHttpRequest;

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

    // --- Native entry points -------------------------------------------
    // Called from C++: src/main.cpp (__patchRpgCore) and
    // src/hermes/runtime.cpp (__triggerOnload, __tickFrame).
    global.__patchRpgCore = function() {
        MV.run('rpgcore');
    };

    global.__triggerOnload = function() {
        MV.run('onload');
        if (typeof global.onload === 'function') {
            global.onload();
        }
        _emit('load', {});
    };
