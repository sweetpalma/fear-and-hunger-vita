	// ===================================================================
	// registry.js - shim patch registry, phases and feature flags
	// ===================================================================
	//
	// Modules register patches instead of mutating RPG Maker MV directly at
	// load time:
	//
	//     MV.patch({ id: 'render.tilemap', phase: 'onload', configFlag: 'gpuLighting',
	//                requires: ['Tilemap'], kind: 'transparent',
	//                patches: ['Tilemap.prototype.setData'] }, function () { ... });
	//
	// 'patches' claims ownership of a target: if two patches claim the same one,
	// the second silently shadows the first, so the registry warns. 'wraps' is
	// for deliberately decorating a target owned by an earlier module (what the
	// profilers in debug.js do) and never warns.
	//
	// Load order comes from manifest.json; within a phase, patches run in
	// registration order. The native entry points in env.js drive the phases:
	//   'rpgcore' <- window.__patchRpgCore()  (after js/rpg_core.js)
	//   'onload'  <- window.__triggerOnload() (after all 46 plugins)

	var MV = {};
	global.MV = MV;

	// --- Runtime config ------------------------------------------------
	// Transparent patches keep RPG Maker MV semantics identical and only make
	// things faster or smaller. Approximations trade exact MV behaviour for
	// Vita performance; set pureMode = true to disable all of them at once and
	// compare against desktop behaviour.
	MV.config = {
		// transparent
		nativeInterpreter: true,    // C++ Game_Interpreter (src/native/mv/interpreter.cpp)

		// approximations (behaviour-altering)
		throttleEvents: true,       // event update throttling
		cullSprites: true,          // viewport culling and stationary sprite throttle
		incrementalRefresh: true,   // refresh only switch or variable-dependent events
		gpuLighting: true,          // native lightmap instead of TerraxLighting
		pluginDisables: true,       // skip heavy PC-only plugin work
		lazyCharacterSprites: true, // no Sprite_Character for events without a graphic
		playerDashControl: true,    // dash setting, Square dashes, L/R act as Shift (coin, bow)
		deferImageSwap: true,       // hold the old sprite until the new bitmap finishes decoding
		screenTone: true,           // approximate command 223 screen tone (blindness, washes)
		scrollTextPaging: true,     // page long Show Scrolling Text instead of one huge texture

		// approximations (common event capping)
		capCommonEvents: true,      // shared per-frame time budget instead of 1/16 rate
		commonEventBudgetMs: 2,     // max time to spend on common events per frame (0 = no cap)
		commonEventBoostMs: 10,     // max time to spend on common events for a few frames after a real change
		commonEventBoostFrames: 45, // number of frames to keep the boost after a real change
		commonEventMessageMs: 1,    // budget ceiling while a message window is busy (-1 = no cap)
		uncappedCommonEvents: [88], // common events that ignore the budget (e.g. for input)

		// frame capping
		frameCap: 60,               // applied to every scene; 0 = runtime default (60)

		// meta
		pureMode: false,            // force every 'approximation' patch off
		profile: false,             // run the profilers in debug.js
		deepEventProfile: false,    // per-event timing in MapProf/EvProf (costs ~2 us per event update)
		saveHotkey: true            // Vita Select / desktop F5 opens Scene_Save
	};

	// --- Registration --------------------------------------------------
	MV._queue = [];
	MV._targets = Object.create(null);

	MV.patch = function (spec, fn) {
		if (!spec || !spec.id || !spec.phase) {
			throw new Error('MV.patch: spec needs an id and a phase');
		}
		MV._queue.push({ spec: spec, fn: fn, done: false });
	};

	// Wrap obj[name], recording ownership so a second wrap of the same target
	// is reported instead of silently shadowing the first one.
	MV.wrap = function (owner, obj, name, factory) {
		var key = (obj && obj.constructor && obj.constructor.name ? obj.constructor.name + '.' : '') + name;
		MV._claim(owner, key);
		obj[name] = factory(obj[name]);
		return obj[name];
	};

	MV._claim = function (owner, key) {
		var prev = MV._targets[key];
		if (prev && prev !== owner) {
			console.warn('MV: ' + key + ' patched by both ' + prev + ' and ' + owner);
		}
		MV._targets[key] = owner;
	};

	// --- Execution -----------------------------------------------------
	MV._skipReason = function (spec) {
		if (spec.configFlag && MV.config[spec.configFlag] === false) {
			return 'config ' + spec.configFlag + '=false';
		}
		if (MV.config.pureMode && spec.kind === 'approximation') {
			return 'pureMode';
		}
		var req = spec.requires;
		if (req) {
			for (var i = 0; i < req.length; i++) {
				if (typeof global[req[i]] === 'undefined') {
					return 'missing ' + req[i];
				}
			}
		}
		return null;
	};

	MV.run = function (phase) {
		var ran = 0, skipped = [], failed = [];
		var t0 = __native.now();
		for (var i = 0; i < MV._queue.length; i++) {
			var entry = MV._queue[i];
			var spec = entry.spec;
			if (spec.phase !== phase || entry.done) continue;
			entry.done = true;

			var reason = MV._skipReason(spec);
			if (reason) {
				skipped.push(spec.id + '(' + reason + ')');
				continue;
			}
			if (spec.patches) {
				for (var p = 0; p < spec.patches.length; p++) {
					MV._claim(spec.id, spec.patches[p]);
				}
			}
			try {
				entry.fn();
				ran++;
			} catch (e) {
				failed.push(spec.id);
				console.error('MV: patch ' + spec.id + ' failed:', e && e.message);
				if (e && e.stack) console.error(e.stack);
			}
		}
		var dt = __native.now() - t0;
		console.log('MV.run(' + phase + '): ' + ran + ' applied, ' + skipped.length +
			' skipped, ' + failed.length + ' failed in ' + dt.toFixed(1) + 'ms' +
			(skipped.length ? ' [skipped: ' + skipped.join(' ') + ']' : '') +
			(failed.length ? ' [FAILED: ' + failed.join(' ') + ']' : ''));
	};
