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

