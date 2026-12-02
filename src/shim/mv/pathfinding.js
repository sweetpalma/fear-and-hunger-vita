	// ===================================================================
	// mv/pathfinding.js - O(1) event occupancy, guard chase & move hooks
	// ===================================================================

	MV.patch({
		id: 'gameplay.pathfinding',
		phase: 'onload',
		flag: 'fastPathfinding',
		kind: 'transparent',
		// setupEvents is owned by 'gameplay.map-refresh' and the three movement methods by
		// 'gameplay.events'; this patch only decorates them.
		wraps: [
			'Game_Map.prototype.setupEvents',
			'Game_CharacterBase.prototype.moveStraight',
			'Game_CharacterBase.prototype.moveDiagonally',
			'Game_CharacterBase.prototype.jump'
		],
		patches: [
			'Game_Map.prototype.eventsXyNt',
			'Game_Character.prototype.findDirectionTo',
			'Game_Event.prototype.searchLimit',
			'Game_Event.prototype.updateChaseMovement',
			'Game_CharacterBase.prototype.setPosition',
			'Game_CharacterBase.prototype.copyPosition',
			'Game_CharacterBase.prototype.locate',
			'Game_CharacterBase.prototype.setThrough'
		]
	}, function () {
		// --- O(1) event occupancy hash for eventsXyNt() ---
		// Vanilla eventsXyNt() filters all map events on every call, and it is called from
		// canPass() -> isCollidedWithCharacters() for *every* move attempt: the player's own
		// movement, each self-moving event, and ~2,000 times per A* search in findDirectionTo()
		// (YEP_EventChasePlayer guards). On a 328-event map that is the single biggest reason
		// Game_Player.update and event movement scale with map size.
		//
		// A persistent tile -> events hash replaces the scan. It is kept exact by updating the
		// two buckets involved whenever an event changes tile or through-ness, so it never goes
		// stale (a snapshot rebuilt per findDirectionTo(), as before, left every other caller
		// on the O(N) path and re-allocated the whole hash per search).
		if (typeof global.Game_Map === 'function' && typeof global.Game_Character === 'function') {
			var _emptyArr = [];
			var _occ = null;        // packed tile key -> array of non-through events
			var _occSrc = null;     // $gameMap._events identity the hash was built from

			function _occKey(x, y) {
				return (x & 0x3FF) | ((y & 0x3FF) << 10);
			}

			function _occBuild(map) {
				var occ = Object.create(null);
				var evs = map.events();
				for (var i = 0; i < evs.length; i++) {
					var e = evs[i];
					if (!e || e._through) continue;
					var k = _occKey(e._x, e._y);
					var b = occ[k];
					if (b) b.push(e); else occ[k] = [e];
				}
				_occ = occ;
				_occSrc = map._events;
				return occ;
			}

			// Rebuilt whenever _events changes identity (map change, save load, event spawn).
			function _occEnsure(map) {
				var occ = _occ;
				if (occ === null || _occSrc !== map._events) occ = _occBuild(map);
				return occ;
			}

			// setupEvents() assigns a fresh _events array and *then* fills it, so a query made
			// part-way through would cache a partial hash against the final array identity.
			// Drop the hash once setup is finished instead of relying on identity alone.
			var _origOccSetupEvents = global.Game_Map.prototype.setupEvents;
			global.Game_Map.prototype.setupEvents = function() {
				_origOccSetupEvents.call(this);
				_occ = null;
				_occSrc = null;
			};

			function _occDrop(ev, x, y) {
				if (_occ === null) return;
				var b = _occ[_occKey(x, y)];
				if (!b) return;
				var i = b.indexOf(ev);
				if (i >= 0) b.splice(i, 1);
			}

			function _occAdd(ev, x, y) {
				if (_occ === null) return;
				var k = _occKey(x, y);
				var b = _occ[k];
				if (b) {
					if (b.indexOf(ev) < 0) b.push(ev);
				} else {
					_occ[k] = [ev];
				}
			}

			// Called by the hooks below after an event's tile or through flag changed.
			global.__mvOccMoved = function(ev, ox, oy, oThrough) {
				if (_occ === null || ev._eventId === undefined) return;
				var nThrough = !!ev._through;
				if (!oThrough) _occDrop(ev, ox, oy);
				if (!nThrough) _occAdd(ev, ev._x, ev._y);
			};

			global.Game_Map.prototype.eventsXyNt = function(x, y) {
				var occ = _occEnsure(this);
				return occ[_occKey(x, y)] || _emptyArr;
			};

			// --- Keep the hash exact: hook every writer of _x/_y/_through ---
			var CB = global.Game_CharacterBase;
			function _hookMove(name) {
				if (!CB || typeof CB.prototype[name] !== 'function') return;
				var orig = CB.prototype[name];
				CB.prototype[name] = function() {
					if (this._eventId === undefined || _occ === null) {
						return orig.apply(this, arguments);
					}
					var ox = this._x, oy = this._y, ot = !!this._through;
					var r = orig.apply(this, arguments);
					if (this._x !== ox || this._y !== oy || !!this._through !== ot) {
						global.__mvOccMoved(this, ox, oy, ot);
					}
					return r;
				};
			}
			_hookMove('setPosition');
			_hookMove('copyPosition');
			_hookMove('locate');
			_hookMove('moveStraight');
			_hookMove('moveDiagonally');
			_hookMove('jump');
			_hookMove('setThrough');

			// Optional self-check: compares the hash against a full scan and logs any divergence.
			// Off by default; enable MV.flags.verifyOccupancy when touching the hooks above.
			if (MV.flags.verifyOccupancy) {
				var _vOrig = global.Game_Map.prototype.eventsXyNt;
				var _vCount = 0;
				global.Game_Map.prototype.eventsXyNt = function(x, y) {
					var fast = _vOrig.call(this, x, y);
					var slow = [];
					var evs = this.events();
					for (var i = 0; i < evs.length; i++) {
						var e = evs[i];
						if (e && e._x === x && e._y === y && !e._through) slow.push(e);
					}
					if (fast.length !== slow.length) {
						if (_vCount++ < 20) {
							console.error('MV occupancy mismatch at ' + x + ',' + y +
								': hash=' + fast.length + ' scan=' + slow.length +
								' (ids hash=' + fast.map(function(e) { return e._eventId; }).join(',') +
								' scan=' + slow.map(function(e) { return e._eventId; }).join(',') + ')');
						}
						return slow;
					}
					return fast;
				};
				console.log('MV: occupancy hash verification enabled (slow)');
			}

			var _origFindDir = global.Game_Character.prototype.findDirectionTo;
			global.Game_Character.prototype.findDirectionTo = function(goalX, goalY) {
				// The hash is now live, so A* needs no snapshot: it only reads positions.
				if (global.$gameMap) _occEnsure(global.$gameMap);
				return _origFindDir.call(this, goalX, goalY);
			};

			if (typeof global.Game_Event === 'function') {
				global.Game_Event.prototype.searchLimit = function() {
					return 8;
				};
				if (global.Game_Event.prototype.updateChaseMovement) {
					var _origChaseMove = global.Game_Event.prototype.updateChaseMovement;
					global.Game_Event.prototype.updateChaseMovement = function() {
						if (this._stopCount > 0 && this._chasePlayer) {
							var direction = this.findDirectionTo(global.$gamePlayer.x, global.$gamePlayer.y);
							if (direction > 0) {
								this.moveStraight(direction);
								if (!this.isMovementSucceeded()) {
									this._stopCount = -6;
								}
							} else {
								this._stopCount = -8;
							}
							return;
						}
						return _origChaseMove.call(this);
					};
				}
			}
		}
	});
