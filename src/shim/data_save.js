    // ===================================================================
    // data_save.js - lazy database/map loading and save serialisation
    // ===================================================================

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
    });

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
    });

    FH.patch({
        id: 'save.storage',
        phase: 'onload',
        kind: 'transparent',
        patches: [
            'DataManager.loadGlobalInfo',
            'DataManager.saveGlobalInfo',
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
