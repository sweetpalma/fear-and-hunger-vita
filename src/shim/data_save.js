    // ===================================================================
    // data_save.js - lazy database/map loading and save serialisation
    // ===================================================================

    // Byte-budgeted LRU for the lazy script caches.
    //
    // The caches these replace were capped by entry count and only appended on a
    // miss, never reordered on a hit -- so they were FIFO queues, and a hot entry
    // was evicted as readily as a cold one. Both caps also sat below the working
    // set: the map script cache held 96 entries against 125-185 split events per
    // dense map (Map166 is 185), and the common event cache held 128 against 315.
    // Game_Event.updateParallel and Game_CommonEvent.update both re-read .list
    // every time their interpreter finishes its list, so an evicted entry is
    // re-read from the PAK and re-parsed, over and over. With entries like
    // Map183 event #9 (83 KB) and CE#41 (108 KB) that is a multi-frame stall.
    //
    // Counting bytes instead of entries bounds RAM honestly while letting a whole
    // map's worth of small scripts stay resident. get() is O(1); the O(n) scan for
    // the eviction victim only runs on a miss, which has already paid for a file
    // read and a JSON.parse.
    function _fhByteLru(budgetBytes) {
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
                    // Never evict the entry just inserted: a single script larger
                    // than the whole budget would otherwise be dropped immediately
                    // and re-read on the very next access.
                    if (oldKey === null || oldKey === String(key)) break;
                    bytes -= map[oldKey].b;
                    delete map[oldKey];
                }
            }
        };
    }

    FH.patch({
        id: 'data.lazy-db',
        phase: 'onload',
        flag: 'lazyData',
        kind: 'transparent',
        patches: ['DataManager.loadDataFile']
    }, function () {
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
                    var cePROF = !!FH.flags.profile;
                    var ceCache = _fhByteLru((+FH.flags.commonEventCacheKB || 2048) * 1024);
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
                                        var lst = ceCache.get(idx);
                                        if (lst !== undefined) return lst;
                                        var t0 = cePROF ? __native.now() : 0;
                                        var raw = __native.readText('data/common_events/' + idx + '.json');
                                        lst = raw ? JSON.parse(raw) : [];
                                        ceCache.put(idx, lst, raw ? raw.length : 0);
                                        if (cePROF) {
                                            var dt = __native.now() - t0;
                                            if (dt > 5) {
                                                console.log('CEScriptLoad CE#' + idx + ': ' + dt.toFixed(0) +
                                                    'ms (' + Math.round((raw ? raw.length : 0) / 1024) + 'KB)');
                                            }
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
    });

    var _clearVitaMapCache = null;

    FH.patch({
        id: 'data.map-cache',
        phase: 'onload',
        flag: 'mapCache',
        kind: 'transparent',
        patches: ['DataManager.loadMapData']
    }, function () {
        // LRU cache of the last 4 parsed $dataMap objects + lazy on-demand map event command lists
        if (typeof DataManager !== 'undefined' && DataManager.loadMapData) {
            var _vitaMapCache = {};
            var _vitaMapOrder = [];
            _clearVitaMapCache = function() {
                _vitaMapCache = {};
                _vitaMapOrder = [];
            };
            var _msPROF = !!FH.flags.profile;
            var _mapScripts = _fhByteLru((+FH.flags.mapScriptCacheKB || 1536) * 1024);
            function _attachLazyMapScripts(mapTag, mapObj) {
                if (!mapObj || !mapObj.events) return;
                for (var i = 0; i < mapObj.events.length; i++) {
                    var ev = mapObj.events[i];
                    if (!ev || !ev._lazy || !ev.pages) continue;
                    (function(evId, pages) {
                        // Constant per event: hoisted out of the getter, which runs every time
                        // an interpreter re-reads page.list.
                        var key = mapTag + '/' + evId;
                        for (var p = 0; p < pages.length; p++) {
                            (function(pageIdx, pageObj) {
                                if (!pageObj || pageObj.list !== null) return;
                                Object.defineProperty(pageObj, 'list', {
                                    enumerable: true,
                                    configurable: true,
                                    get: function() {
                                        var lists = _mapScripts.get(key);
                                        if (lists === undefined) {
                                            var t0 = _msPROF ? __native.now() : 0;
                                            var raw = __native.readText('data/map_scripts/' + key + '.json');
                                            lists = raw ? JSON.parse(raw) : [];
                                            _mapScripts.put(key, lists, raw ? raw.length : 0);
                                            if (_msPROF) {
                                                var dt = __native.now() - t0;
                                                if (dt > 5) {
                                                    console.log('MapScriptLoad ' + key + ': ' + dt.toFixed(0) +
                                                        'ms (' + Math.round((raw ? raw.length : 0) / 1024) + 'KB)');
                                                }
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
    });

    FH.patch({
        id: 'save.storage',
        phase: 'onload',
        kind: 'transparent',
        patches: [
            'DataManager.loadGlobalInfo',
            'DataManager.saveGlobalInfo',
            'DataManager.saveGameWithoutRescue',
            'DataManager.loadGameWithoutRescue',
            'StorageManager.localFileDirectoryPath',
            'StorageManager.localFileExists',
            'StorageManager.saveToLocalFile',
            'StorageManager.backup',
            'StorageManager.restoreBackup',
            'StorageManager.loadFromLocalFile',
            'StorageManager.loadFromLocalBackupFile',
            'StorageManager.remove'
        ]
    }, function () {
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
            if (DataManager.loadGameWithoutRescue) {
                var _origLoadGameWithoutRescue = DataManager.loadGameWithoutRescue;
                DataManager.loadGameWithoutRescue = function(savefileId) {
                    if (_clearVitaMapCache) _clearVitaMapCache();
                    if (this.isThisGameFile(savefileId)) {
                        // Drop old $game* graphs and collect before JsonEx.parse allocates the loaded save.
                        this.createGameObjects();
                        __native.gc();
                    }
                    return _origLoadGameWithoutRescue.call(this, savefileId);
                };
            }
            if (typeof StorageManager !== 'undefined') {
                // Save directly into __native.saveDir() instead of www/save/,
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
                // Stream save JSON directly to disk in 32 KB chunks instead of calling
                // JSON.stringify() on the entire save object graph. On Vita, saves >1.03 MB
                // cause Hermes's JSONStringifyer SmallVector<char16_t> to double from 2.06 MB
                // to 4.12 MB, which aborts with LLVM OOM when Newlib heap is fragmented.
                if (typeof __native.writeOpen === 'function' && typeof global.JsonEx !== 'undefined') {
                    var _origSaveGameWithoutRescue = DataManager.saveGameWithoutRescue;
                    var _hasOwn = Object.prototype.hasOwnProperty;
                    var _CHUNK_BYTES = 32768;

                    global.JsonEx.stringifyToFile = function(object, filePath) {
                        var circular = [];
                        global.JsonEx._id = 1;
                        var fd = -1;
                        var writeErr = null;
                        try {
                            var encoded = global.JsonEx._encode(object, circular, 0);
                            fd = __native.writeOpen(filePath);
                            if (fd < 0) {
                                throw new Error('Failed to open save file: ' + filePath);
                            }
                            var buf = [];
                            var bufLen = 0;
                            function flush() {
                                if (buf.length === 0) return;
                                var chunk = buf.join('');
                                buf.length = 0;
                                bufLen = 0;
                                if (!__native.writeChunk(fd, chunk)) {
                                    throw new Error('Failed to write save chunk: ' + filePath);
                                }
                            }
                            function emit(s) {
                                buf.push(s);
                                bufLen += s.length;
                                if (bufLen >= _CHUNK_BYTES) flush();
                            }
                            function emitResolved(val) {
                                if (val === null) {
                                    emit('null');
                                    return;
                                }
                                var t = typeof val;
                                if (t === 'string') {
                                    emit(JSON.stringify(val));
                                    return;
                                }
                                if (t === 'number') {
                                    emit(isFinite(val) ? String(val) : 'null');
                                    return;
                                }
                                if (t === 'boolean') {
                                    emit(val ? 'true' : 'false');
                                    return;
                                }
                                if (Array.isArray(val)) {
                                    emit('[');
                                    for (var i = 0, len = val.length; i < len; i++) {
                                        if (i > 0) emit(',');
                                        var el = val[i];
                                        if (el !== null && typeof el === 'object' && typeof el.toJSON === 'function') {
                                            el = el.toJSON(String(i));
                                        }
                                        var et = typeof el;
                                        if (et === 'undefined' || et === 'function' || et === 'symbol') {
                                            emit('null');
                                        } else {
                                            emitResolved(el);
                                        }
                                    }
                                    emit(']');
                                    return;
                                }
                                emit('{');
                                var first = true;
                                for (var key in val) {
                                    if (!_hasOwn.call(val, key)) continue;
                                    var kv = val[key];
                                    if (kv !== null && typeof kv === 'object' && typeof kv.toJSON === 'function') {
                                        kv = kv.toJSON(key);
                                    }
                                    var kt = typeof kv;
                                    if (kt === 'undefined' || kt === 'function' || kt === 'symbol') continue;
                                    if (!first) emit(',');
                                    first = false;
                                    emit(JSON.stringify(key));
                                    emit(':');
                                    emitResolved(kv);
                                }
                                emit('}');
                            }
                            var root = encoded;
                            if (root !== null && typeof root === 'object' && typeof root.toJSON === 'function') {
                                root = root.toJSON('');
                            }
                            var rt = typeof root;
                            if (rt === 'undefined' || rt === 'function' || rt === 'symbol') {
                                emit('null');
                            } else {
                                emitResolved(root);
                            }
                            flush();
                        } catch (e) {
                            writeErr = e;
                        } finally {
                            if (fd >= 0) {
                                var closedOk = __native.writeClose(fd);
                                if (!closedOk && !writeErr) {
                                    writeErr = new Error('Failed to close save file: ' + filePath);
                                }
                            }
                            global.JsonEx._cleanMetadata(object);
                            global.JsonEx._restoreCircularReference(circular);
                        }
                        if (writeErr) throw writeErr;
                    };

                    DataManager.saveGameWithoutRescue = function(savefileId) {
                        if (!StorageManager.isLocalMode()) {
                            return _origSaveGameWithoutRescue.call(this, savefileId);
                        }
                        var filePath = StorageManager.localFilePath(savefileId);
                        global.JsonEx.stringifyToFile(this.makeSaveContents(), filePath);
                        this._lastAccessedId = savefileId;
                        var globalInfo = this.loadGlobalInfo() || [];
                        globalInfo[savefileId] = this.makeSavefileInfo();
                        this.saveGlobalInfo(globalInfo);
                        if (typeof global.OrangeAutoSave !== 'undefined' &&
                            global.OrangeAutoSave.Param &&
                            global.OrangeAutoSave.Param.autoSaveSlot) {
                            global.OrangeAutoSave.Param.currentSaveSlot = savefileId;
                        }
                        return true;
                    };
                }
            }
        }
    });

    FH.patch({
        id: 'save.jsonex',
        phase: 'onload',
        flag: 'fastJsonEx',
        kind: 'transparent',
        patches: ['JsonEx._encode', 'JsonEx._decode', 'JsonEx._cleanMetadata']
    }, function () {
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
    });
