	// ===================================================================
	// core/cache.js - centralized JS caches, LRU helpers, and GC control
	// ===================================================================

	// Byte-budgeted LRU (used by lazy CommonEvents & map script caches).
	// Counting bytes instead of entries bounds RAM honestly while keeping a
	// whole map's worth of small scripts resident; never evicts the entry
	// just inserted so a single oversized script isn't dropped immediately.
	function _byteLru(budgetBytes) {
		var map = Object.create(null);
		var bytes = 0;
		var tick = 0;
		return {
			get: function(key) {
				var e = map[key];
				if (e === undefined) return undefined;
				e.t = ++tick;
				return e.v;
			},
			put: function(key, value, b) {
				var prev = map[key];
				if (prev !== undefined) bytes -= prev.b;
				map[key] = { v: value, b: b, t: ++tick };
				bytes += b;
				while (bytes > budgetBytes) {
					var oldKey = null;
					var oldTick = Infinity;
					for (var k in map) {
						if (map[k].t < oldTick) {
							oldTick = map[k].t;
							oldKey = k;
						}
					}
					if (oldKey === null || oldKey === String(key)) break;
					bytes -= map[oldKey].b;
					delete map[oldKey];
				}
			},
			clear: function() {
				map = Object.create(null);
				bytes = 0;
				tick = 0;
			}
		};
	}

	// Count-bounded LRU (used by lazy Troops & $dataMap caches).
	function _countLru(maxEntries) {
		var map = Object.create(null);
		var order = [];
		return {
			get: function(key) {
				var k = String(key);
				if (!(k in map)) return undefined;
				var idx = order.indexOf(k);
				if (idx >= 0) order.splice(idx, 1);
				order.push(k);
				return map[k];
			},
			put: function(key, value) {
				var k = String(key);
				if (k in map) {
					var idx = order.indexOf(k);
					if (idx >= 0) order.splice(idx, 1);
				}
				map[k] = value;
				order.push(k);
				while (order.length > maxEntries) {
					var evict = order.shift();
					delete map[evict];
				}
			},
			clear: function() {
				map = Object.create(null);
				order = [];
			}
		};
	}

	// --- Cache Registry ---
	// Modules register their caches with a scope ('session' for run-scoped data
	// cleared on title return / save load, or 'save' for save-slot metadata).
	var _caches = [];
	function _registerCache(name, scope, clearFn) {
		for (var i = 0; i < _caches.length; i++) {
			if (_caches[i].name === name) {
				_caches[i].scope = scope;
				_caches[i].clear = clearFn;
				return;
			}
		}
		_caches.push({ name: name, scope: scope || 'session', clear: clearFn });
	}

	function _clearCaches(scope) {
		for (var i = 0; i < _caches.length; i++) {
			if (!scope || _caches[i].scope === scope) {
				try { _caches[i].clear(); } catch (e) {}
			}
		}
	}

	MV.cache = {
		byteLru: _byteLru,
		countLru: _countLru,
		register: _registerCache,
		clear: _clearCaches
	};

	// --- Centralized GC & Native Memory Reclaim ---
	var _memCfg = (typeof __native.memoryConfig === 'function') ? __native.memoryConfig() : null;
	var _gcConfig = {
		jsHeapMB:          (_memCfg && _memCfg.gcJsHeapMB > 0)         ? _memCfg.gcJsHeapMB         : 36,
		canvasMapMB:       (_memCfg && _memCfg.gcCanvasMapMB > 0)      ? _memCfg.gcCanvasMapMB      : 20,
		canvasUiMB:        (_memCfg && _memCfg.gcCanvasUiMB > 0)       ? _memCfg.gcCanvasUiMB       : 28,
		imageCacheKeep:    (_memCfg && _memCfg.imageCacheKeep > 0)     ? _memCfg.imageCacheKeep     : 16,
		imageCacheTilesets:(_memCfg && _memCfg.imageCacheTilesets > 0) ? _memCfg.imageCacheTilesets : 8,
		imageCacheLimitPix:(_memCfg && _memCfg.imageCacheLimitPix > 0) ? _memCfg.imageCacheLimitPix : 6 * 1000 * 1000
	};

	function _unloadCpu() {
		if (typeof __native.canvasUnloadCpu === 'function') {
			__native.canvasUnloadCpu();
		}
	}

	function _trimImageCache(keepCount, keepTilesets) {
		if (typeof global.ImageManager === 'undefined' ||
			!global.ImageManager._imageCache ||
			!global.ImageManager._imageCache._items) return;
		var keep = (keepCount !== undefined) ? keepCount : _gcConfig.imageCacheKeep;
		var keepTs = (keepTilesets !== undefined) ? keepTilesets : _gcConfig.imageCacheTilesets;
		var items = global.ImageManager._imageCache._items;
		var candidates = [];
		var tilesetKeys = [];
		for (var k in items) {
			if (k.indexOf('img/system/') === -1) {
				var it = items[k];
				if (it && it.bitmap && (!global.ImageManager._imageCache._mustBeHeld || !global.ImageManager._imageCache._mustBeHeld(it))) {
					if (k.indexOf('img/tilesets/') !== -1) {
						tilesetKeys.push({ key: k, touch: it.touch || 0 });
					} else {
						candidates.push({ key: k, touch: it.touch || 0 });
					}
				}
			}
		}
		if (tilesetKeys.length > keepTs) {
			tilesetKeys.sort(function(a, b) { return a.touch - b.touch; });
			for (var t = 0; t < tilesetKeys.length - keepTs; t++) {
				delete items[tilesetKeys[t].key];
			}
		}
		if (candidates.length <= keep) return;
		candidates.sort(function(a, b) { return a.touch - b.touch; });
		var toDrop = candidates.length - keep;
		for (var i = 0; i < toDrop; i++) {
			delete items[candidates[i].key];
		}
	}

	function _collect(opts) {
		var o = opts || {};
		if (o.clearScope) _clearCaches(o.clearScope);
		if (o.trimImages !== false) {
			_trimImageCache(typeof o.trimImages === 'number' ? o.trimImages : _gcConfig.imageCacheKeep);
		}
		if (o.unloadCpu !== false) _unloadCpu();
		__native.gc();
	}

	function _onSceneChange(fromName, toName) {
		_unloadCpu();
		if (fromName === 'none' || fromName === 'Scene_Boot') return false;
		var battleXfer  = (fromName === 'Scene_Battle' || toName === 'Scene_Battle');
		var titleReturn = (toName === 'Scene_Title' && fromName !== 'Scene_PretitleMap');
		var mapXfer     = (fromName === 'Scene_Map' && toName === 'Scene_Map');
		var canvasLimit = mapXfer ? _gcConfig.canvasMapMB : _gcConfig.canvasUiMB;
		if (titleReturn) {
			_collect({ clearScope: 'session', trimImages: _gcConfig.imageCacheKeep, unloadCpu: false });
			return true;
		}
		if (battleXfer || __native.memUsageMB() > _gcConfig.jsHeapMB || __native.canvasStats().mb > canvasLimit) {
			_collect({ trimImages: _gcConfig.imageCacheKeep, unloadCpu: false });
			return true;
		}
		return false;
	}

	function _onSaveLoad() {
		_collect({ clearScope: 'session', trimImages: _gcConfig.imageCacheKeep, unloadCpu: true });
	}

	MV.gc = {
		config: _gcConfig,
		unloadCpu: _unloadCpu,
		trimImageCache: _trimImageCache,
		collect: _collect,
		onSceneChange: _onSceneChange,
		onSaveLoad: _onSaveLoad
	};
