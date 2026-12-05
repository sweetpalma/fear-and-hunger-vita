	// ===================================================================
	// mv/dash.js - player-controlled dashing and the L/R Shift alias
	// ===================================================================
	//
	// TDDP_ManageDashing ships with Force Dashing and Remove Always Dash Option on, so
	// Square is inert and there is no setting. This restores vanilla MV dash semantics.
	// Dash *availability* is left alone: CE#88 gates it on skill 71 'Dash' via
	// YEP_DashToggle, which lands in $gameMap.isDashDisabled().

	MV.patch({
		id: 'gameplay.dash-control',
		phase: 'onload',
		requires: ['Game_Player', 'ConfigManager', 'Input'],
		configFlag: 'playerDashControl',
		kind: 'approximation',
		patches: [
			'Game_Player.prototype.updateDashing',
			'Game_Player.prototype.isDashButtonPressed',
			'Input.isPressed'
		]
	}, function () {
		var P = global.Game_Player.prototype;
		var Input = global.Input;

		// L/R count as Shift for the game's own checks -- 591 `Conditional Branch: Button
		// 'shift'` commands in the map data (Lucky coin boost, bow firing) -- because Square
		// is awkward to hold while pressing Cross. Dashing is excluded below. The native
		// keycodes are untouched, so L/R still page menus.
		// For an exclusive split (Square dashes only), drop the 'shift' term here.
		if (!Input.__mvOrigIsPressed) {
			Input.__mvOrigIsPressed = Input.isPressed;
			Input.isPressed = function(keyName) {
				var orig = Input.__mvOrigIsPressed;
				if (keyName === 'shift') {
					return !!(orig.call(this, 'shift') ||
						orig.call(this, 'pageup') ||
						orig.call(this, 'pagedown'));
				}
				return orig.call(this, keyName);
			};
		}
		// Parked on Input, not captured in a local, so re-running cannot wrap the wrapper.
		var _origIsPressed = Input.__mvOrigIsPressed;

		// Unwrapped on purpose: dashing stays on Square, the L/R alias must not reach it.
		P.isDashButtonPressed = function() {
			var held = !!_origIsPressed.call(Input, 'shift');
			return global.ConfigManager.alwaysDash ? !held : held;
		};

		// TDDP's trailing `|| $gameTemp.isDestinationValid()` is dropped: it is for desktop
		// click-to-move, and would make touch-to-move ignore the Always Dash setting.
		P.updateDashing = function() {
			if (this.isMoving()) return;
			if (this.canMove() && !this.isInVehicle() && !global.$gameMap.isDashDisabled()) {
				this._dashing = this.isDashButtonPressed();
			} else {
				this._dashing = false;
			}
		};

		// ConfigManager.alwaysDash is vanilla and already persisted by makeData/applyData,
		// so the symbol is deliberately not registered in Yanfly.Param.OptionsSymbols.
		if (typeof global.ConfigManager.alwaysDash !== 'boolean') {
			global.ConfigManager.alwaysDash = false;
		}

		// Code fields are JSON-encoded strings: YEP_OptionsCore JSON.parse()s each before
		// running it. Bodies are verbatim from the shipped 'Command Remember' option.
		// Keep 'Enable' assigning to `enabled`: it is not a parameter of the rewritten
		// function, so it leaks to the global that 'MakeCommandCode' then reads. Looks
		// wrong, is load-bearing.
		var entry = {
			'Name': 'Always Dash',
			'HelpDesc': JSON.stringify('Dash by default while moving.\nHold the dash button to walk instead.'),
			'Symbol': 'alwaysDash',
			'ShowHide': JSON.stringify('show = true;'),
			'Enable': JSON.stringify('enabled = true;'),
			'Ext': JSON.stringify('ext = 0;'),
			'MakeCommandCode': JSON.stringify('this.addCommand(name, symbol, enabled, ext);'),
			'DrawItemCode': JSON.stringify(
				'var rect = this.itemRectForText(index);\n' +
				'var statusWidth = this.statusWidth();\n' +
				'var titleWidth = rect.width - statusWidth;\n' +
				'this.resetTextColor();\n' +
				'this.changePaintOpacity(this.isCommandEnabled(index));\n' +
				'this.drawOptionsName(index);\n' +
				'this.drawOptionsOnOff(index);'),
			'ProcessOkCode': JSON.stringify(
				'var index = this.index();\n' +
				'var symbol = this.commandSymbol(index);\n' +
				'var value = this.getConfigValue(symbol);\n' +
				'this.changeValue(symbol, !value);'),
			'CursorRightCode': JSON.stringify(
				'var index = this.index();\n' +
				'var symbol = this.commandSymbol(index);\n' +
				'var value = this.getConfigValue(symbol);\n' +
				'this.changeValue(symbol, true);'),
			'CursorLeftCode': JSON.stringify(
				'var index = this.index();\n' +
				'var symbol = this.commandSymbol(index);\n' +
				'var value = this.getConfigValue(symbol);\n' +
				'this.changeValue(symbol, false);'),
			'DefaultConfigCode': JSON.stringify('ConfigManager[symbol] = false;'),
			'SaveConfigCode': JSON.stringify('config[symbol] = ConfigManager[symbol];'),
			'LoadConfigCode': JSON.stringify('ConfigManager[symbol] = config[symbol];')
		};

		var injected = false;
		var Y = global.Yanfly;
		if (Y && Y.Param && Array.isArray(Y.Param.OptionsCategories)) {
			var cats = Y.Param.OptionsCategories;
			var target = null;
			for (var i = 0; i < cats.length; i++) {
				if (!cats[i] || !Array.isArray(cats[i].OptionsList)) continue;
				for (var j = 0; j < cats[i].OptionsList.length; j++) {
					var o = cats[i].OptionsList[j];
					if (o && o.Symbol === 'alwaysDash') return;
				}
				if (cats[i].Name === 'Controls') target = cats[i];
			}
			if (target) {
				// First in Controls: the only other live entry there is Gamepad Config.
				target.OptionsList.unshift(entry);
				injected = true;
			}
		}

		// Fallback for a build without YEP_OptionsCore, which removed the vanilla entry.
		if (!injected && typeof global.Window_Options === 'function') {
			global.Window_Options.prototype.addGeneralOptions = function() {
				this.addCommand(global.TextManager.alwaysDash, 'alwaysDash');
				this.addCommand(global.TextManager.commandRemember, 'commandRemember');
			};
			console.log('MV: dash-control: no YEP_OptionsCore Controls category, used the vanilla option');
		}
	});
