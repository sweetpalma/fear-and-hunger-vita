"""Explicit lexical eval() -> cached __mvFn().call() patches for Static Hermes.

Hermes treats all eval() calls as indirect (global-scope) by design. These
build-time rewrites preserve exact lexical variable access for RPG Maker MV's
rpg_objects.js and the 12 Yanfly/Olivia/HIME plugins that evaluate formulas
referencing local variables, while memoizing compiled Functions via __mvFn().
"""

import re

DISABLED_PLUGINS = {
    "Archeia_Steamworks",
    "OrangeGreenworks",
    "physical_attack_animation",
}

RPG_OBJECTS_PATCHES = [
    (
        "var value = Math.max(eval(item.damage.formula), 0) * sign;",
        "var value = Math.max((new Function('a', 'b', 'v', 's', 'return (' + item.damage.formula + ')')).call(this, a, b, v, $gameSwitches._data), 0) * sign;",
    ),
    (
        "eval(params[0]);",
        "(new Function(params[0])).call(this);",
    ),
    (
        "result = !!eval(this._params[1]);",
        "result = !!(new Function('return (' + this._params[1] + ')')).call(this);",
    ),
    (
        "value = eval(this._params[4]);",
        "value = (new Function('return (' + this._params[4] + ')')).call(this);",
    ),
    (
        "eval(script);",
        "(new Function(script)).call(this);",
    ),
]

PLUGIN_EVAL_PATCHES = {
    "js/plugins/YEP_OptionsCore.js": [
        (
            "eval(JSON.parse(settings.DefaultConfigCode));",
            "(new Function('settings', 'symbol', 'name', JSON.parse(settings.DefaultConfigCode))).call(this, settings, symbol, name);",
        ),
        (
            "eval(JSON.parse(Yanfly.Param.OptionsSymbols[key].SaveConfigCode));",
            "(new Function('config', 'setting', 'symbol', 'name', 'key', JSON.parse(Yanfly.Param.OptionsSymbols[key].SaveConfigCode))).call(this, config, setting, symbol, name, key);",
        ),
        (
            "eval(JSON.parse(Yanfly.Param.OptionsSymbols[key].LoadConfigCode));",
            "(new Function('config', 'setting', 'symbol', 'name', 'key', JSON.parse(Yanfly.Param.OptionsSymbols[key].LoadConfigCode))).call(this, config, setting, symbol, name, key);",
        ),
        (
            "eval(JSON.parse(data.ShowHide));",
            "show = (new Function('data', 'show', JSON.parse(data.ShowHide) + '; return show;')).call(this, data, show);",
        ),
        (
            "name = eval(code);",
            "name = (new Function('data', 'name', 'return (' + code + ');')).call(this, data, name);",
        ),
        (
            "eval(JSON.parse(data.Enable));",
            "enable = (new Function('data', 'name', 'symbol', 'enable', 'ext', JSON.parse(data.Enable) + '; return enable;')).call(this, data, name, symbol, enable, ext);",
        ),
        (
            "eval(JSON.parse(data.Ext));",
            "ext = (new Function('data', 'name', 'symbol', 'enable', 'ext', JSON.parse(data.Ext) + '; return ext;')).call(this, data, name, symbol, enable, ext);",
        ),
        (
            "eval(JSON.parse(data.MakeCommandCode));",
            "(new Function('data', 'name', 'symbol', 'enable', 'ext', JSON.parse(data.MakeCommandCode))).call(this, data, name, symbol, enable, ext);",
        ),
        (
            "eval(JSON.parse(this._symbolData[symbol].DrawItemCode));",
            "(new Function('index', 'symbol', JSON.parse(this._symbolData[symbol].DrawItemCode))).call(this, index, symbol);",
        ),
        (
            "eval(JSON.parse(this._symbolData[symbol].ProcessOkCode));",
            "(new Function('symbol', JSON.parse(this._symbolData[symbol].ProcessOkCode))).call(this, symbol);",
        ),
        (
            "eval(JSON.parse(this._symbolData[symbol].CursorLeftCode));",
            "(new Function('wrap', 'symbol', JSON.parse(this._symbolData[symbol].CursorLeftCode))).call(this, wrap, symbol);",
        ),
        (
            "eval(JSON.parse(this._symbolData[symbol].CursorRightCode));",
            "(new Function('wrap', 'symbol', JSON.parse(this._symbolData[symbol].CursorRightCode))).call(this, wrap, symbol);",
        ),
    ],
    "js/plugins/YEP_MainMenuManager.js": [
        (
            "Yanfly.MMM.Name[Yanfly.i] = eval(Yanfly.line);",
            "Yanfly.MMM.Name[Yanfly.i] = String(Yanfly.Parameters['Menu ' + Yanfly.i + ' Name']);",
        ),
        (
            "Yanfly.MMM.Symbol[Yanfly.i] = eval(Yanfly.line);",
            "Yanfly.MMM.Symbol[Yanfly.i] = String(Yanfly.Parameters['Menu ' + Yanfly.i + ' Symbol']);",
        ),
        (
            "Yanfly.MMM.Show[Yanfly.i] = eval(Yanfly.line);",
            "Yanfly.MMM.Show[Yanfly.i] = String(Yanfly.Parameters['Menu ' + Yanfly.i + ' Show']);",
        ),
        (
            "Yanfly.MMM.Enabled[Yanfly.i] = eval(Yanfly.line);",
            "Yanfly.MMM.Enabled[Yanfly.i] = String(Yanfly.Parameters['Menu ' + Yanfly.i + ' Enabled']);",
        ),
        (
            "Yanfly.MMM.Ext[Yanfly.i] = eval(Yanfly.line);",
            "Yanfly.MMM.Ext[Yanfly.i] = String(Yanfly.Parameters['Menu ' + Yanfly.i + ' Ext']);",
        ),
        (
            "Yanfly.MMM.MainBind[Yanfly.i] = eval(Yanfly.line);",
            "Yanfly.MMM.MainBind[Yanfly.i] = String(Yanfly.Parameters['Menu ' + Yanfly.i + ' Main Bind']);",
        ),
        (
            "Yanfly.MMM.ActorBind[Yanfly.i] = eval(Yanfly.line);",
            "Yanfly.MMM.ActorBind[Yanfly.i] = String(Yanfly.Parameters['Menu ' + Yanfly.i + ' Actor Bind']);",
        ),
        (
            "if (!eval(show)) return;",
            "if (!(new Function('i', 'return (' + show + ');')).call(this, i)) return;",
        ),
        (
            "name = eval(name);",
            "name = (new Function('i', 'return (' + name + ');')).call(this, i);",
        ),
        (
            "var enabled = eval(Yanfly.MMM.Enabled[i]);",
            "var enabled = Yanfly.MMM.Enabled[i] ? (new Function('i', 'return (' + Yanfly.MMM.Enabled[i] + ');')).call(this, i) : '';",
        ),
        (
            "var ext = eval(Yanfly.MMM.Ext[i]);",
            "var ext = Yanfly.MMM.Ext[i] ? (new Function('i', 'return (' + Yanfly.MMM.Ext[i] + ');')).call(this, i) : '';",
        ),
        (
            "eval(\"this._commandWindow.setHandler('\" + symbol + \"', \" + bind + \")\");",
            "(new Function('symbol', \"this._commandWindow.setHandler('\" + symbol + \"', \" + bind + \")\")).call(this, symbol);",
        ),
        (
            "eval(actorBind);",
            "(new Function('symbol', actorBind)).call(this, symbol);",
        ),
        (
            "return eval(Yanfly.Param.MMMCmdWidth);",
            "return (new Function('return (' + Yanfly.Param.MMMCmdWidth + ');')).call(this);",
        ),
        (
            "return eval(Yanfly.Param.MMMCmdCols);",
            "return (new Function('return (' + Yanfly.Param.MMMCmdCols + ');')).call(this);",
        ),
        (
            "return eval(Yanfly.Param.MMMCmdRows);",
            "return (new Function('return (' + Yanfly.Param.MMMCmdRows + ');')).call(this);",
        ),
        (
            "if (eval(Yanfly.Param.MMMBlurryBG)) {",
            "if ((new Function('return (' + Yanfly.Param.MMMBlurryBG + ');')).call(this)) {",
        ),
        (
            "if (eval(Yanfly.Param.MMMHideGoldWin)) this._goldWindow.hide();",
            "if ((new Function('return (' + Yanfly.Param.MMMHideGoldWin + ');')).call(this)) this._goldWindow.hide();",
        ),
        (
            "if (eval(Yanfly.Param.MMMHideActorWin)) this._statusWindow.hide();",
            "if ((new Function('return (' + Yanfly.Param.MMMHideActorWin + ');')).call(this)) this._statusWindow.hide();",
        ),
    ],
    "js/plugins/YEP_DamageCore.js": [
        (
            "eval(Yanfly.DMG.DamageFlow);",
            "value = (new Function('item', 'a', 'b', 'user', 'target', 's', 'v', 'baseDamage', 'value', 'critical', Yanfly.DMG.DamageFlow + '; return value;')).call(this, item, a, b, user, target, s, v, baseDamage, value, critical);",
        ),
        (
            "eval(item.damage.formula);",
            "value = (new Function('item', 'a', 'b', 'user', 'subject', 'target', 's', 'v', 'sign', 'value', item.damage.formula + '; return value;')).call(this, item, a, b, user, subject, target, s, v, sign, value);",
        ),
        (
            "value = Math.max(eval(item.damage.formula), 0) * sign;",
            "value = Math.max((new Function('item', 'a', 'b', 'user', 'subject', 'target', 's', 'v', 'sign', 'return (' + item.damage.formula + ');')).call(this, item, a, b, user, subject, target, s, v, sign), 0) * sign;",
        ),
    ],
    "js/plugins/YEP_BattleEngineCore.js": [
        (
            "this._conditionFlags[ci] = eval('(' + text + ')');",
            "this._conditionFlags[ci] = (new Function('subject', 'user', 'target', 'targets', 'action', 'item', 'return (' + text + ');')).call(this, subject, user, target, targets, action, item);",
        ),
        (
            "this._trueFlags[ci] = eval('(' + text + ')');",
            "this._trueFlags[ci] = (new Function('subject', 'user', 'target', 'targets', 'action', 'item', 'return (' + text + ');')).call(this, subject, user, target, targets, action, item);",
        ),
        (
            "this._conditionFlags.push(eval(text));",
            "this._conditionFlags.push((new Function('subject', 'user', 'target', 'targets', 'action', 'item', 'return (' + text + ');')).call(this, subject, user, target, targets, action, item));",
        ),
        (
            "var homeX = eval(Yanfly.Param.BECHomePosX);",
            "var homeX = (new Function('index', 'screenWidth', 'screenHeight', 'maxSize', 'partySize', 'statusHeight', 'return (' + Yanfly.Param.BECHomePosX + ');')).call(this, index, screenWidth, screenHeight, maxSize, partySize, statusHeight);",
        ),
        (
            "var homeY = eval(Yanfly.Param.BECHomePosY);",
            "var homeY = (new Function('index', 'screenWidth', 'screenHeight', 'maxSize', 'partySize', 'statusHeight', 'homeX', 'return (' + Yanfly.Param.BECHomePosY + ');')).call(this, index, screenWidth, screenHeight, maxSize, partySize, statusHeight, homeX);",
        ),
        (
            "var homeX = eval(Yanfly.Param.BECFrontPosX);",
            "var homeX = (new Function('index', 'screenWidth', 'screenHeight', 'maxSize', 'partySize', 'statusHeight', 'return (' + Yanfly.Param.BECFrontPosX + ');')).call(this, index, screenWidth, screenHeight, maxSize, partySize, statusHeight);",
        ),
        (
            "var homeY = eval(Yanfly.Param.BECFrontPosY);",
            "var homeY = (new Function('index', 'screenWidth', 'screenHeight', 'maxSize', 'partySize', 'statusHeight', 'homeX', 'return (' + Yanfly.Param.BECFrontPosY + ');')).call(this, index, screenWidth, screenHeight, maxSize, partySize, statusHeight, homeX);",
        ),
        (
            "var speed = eval(Yanfly.Param.BECActionSpeed);",
            "var speed = (new Function('user', 'a', 'maxhp', 'mhp', 'hp', 'maxmp', 'mmp', 'mp', 'maxtp', 'mtp', 'tp', 'atk', 'def', 'mat', 'int', 'mdf', 'res', 'agi', 'luk', 'return (' + Yanfly.Param.BECActionSpeed + ');')).call(this, user, a, maxhp, mhp, hp, maxmp, mmp, mp, maxtp, mtp, tp, atk, def, mat, int, mdf, res, agi, luk);",
        ),
        (
            "var selectIndex = eval(Yanfly.Param.BECEnemyAutoSel);",
            "var selectIndex = (new Function('return (' + Yanfly.Param.BECEnemyAutoSel + ');')).call(this);",
        ),
    ],
    "js/plugins/YEP_BaseParamControl.js": [
        (
            "  var code = Yanfly.Param.BPCFormula[paramId];\n  try {\n    var value = eval(code);",
            "  var code = Yanfly.Param.BPCFormula[paramId];\n  try {\n    var value = (new Function('paramId', 'base', 'plus', 'paramRate', 'buffRate', 'flat', 'minValue', 'maxValue', 'a', 'user', 'subject', 'b', 'target', 's', 'v', 'return (' + code + ');')).call(this, paramId, base, plus, paramRate, buffRate, flat, minValue, maxValue, a, user, subject, b, target, s, v);",
        ),
        (
            "  var code = Yanfly.Param.BPCMaximum[paramId];\n  try {\n    var value = eval(code);",
            "  var code = Yanfly.Param.BPCMaximum[paramId];\n  try {\n    var value = (new Function('paramId', 'customMax', 'a', 'user', 'subject', 'b', 'target', 's', 'v', 'return (' + code + ');')).call(this, paramId, customMax, a, user, subject, b, target, s, v);",
        ),
        (
            "  var code = Yanfly.Param.BPCMinimum[paramId];\n  try {\n    var value = eval(code);",
            "  var code = Yanfly.Param.BPCMinimum[paramId];\n  try {\n    var value = (new Function('paramId', 'customMin', 'a', 'user', 'subject', 'b', 'target', 's', 'v', 'return (' + code + ');')).call(this, paramId, customMin, a, user, subject, b, target, s, v);",
        ),
        (
            "    return eval(Yanfly.Param.BPCLukEffectRate);",
            "    return (new Function('target', 'item', 'skill', 'a', 'user', 'subject', 'b', 's', 'v', 'return (' + Yanfly.Param.BPCLukEffectRate + ');')).call(this, target, item, skill, a, user, subject, b, s, v);",
        ),
    ],
    "js/plugins/YEP_BuffsStatesCore.js": [
        (
            "      var rate = eval(code);",
            "      var rate = (new Function('paramId', 'return (' + code + ');')).call(this, paramId);",
        ),
        (
            "    var code = state.customEffectEval[type];\n    try {\n      eval(code);",
            "    var code = state.customEffectEval[type];\n    try {\n      (new Function('stateId', 'type', 'state', 'a', 'user', 'target', 'origin', 's', 'v', code)).call(this, stateId, type, state, a, user, target, origin, s, v);",
        ),
        (
            "    var code = this.item().modifyTurnBuffEval[paramId];\n    try {\n      eval(code);",
            "    var code = this.item().modifyTurnBuffEval[paramId];\n    try {\n      turn = (new Function('turn', 'paramId', 'target', 'item', 'a', 'b', 'user', 's', 'v', code + '; return turn;')).call(this, turn, paramId, target, item, a, b, user, s, v);",
        ),
        (
            "    var code = this.item().modifyTurnStateEval[stateId];\n    try {\n      eval(code);",
            "    var code = this.item().modifyTurnStateEval[stateId];\n    try {\n      turn = (new Function('turn', 'stateId', 'target', 'item', 'a', 'b', 'user', 'origin', 's', 'v', code + '; return turn;')).call(this, turn, stateId, target, item, a, b, user, origin, s, v);",
        ),
        (
            "    var code = state.customEffectEval[type];\n    try {\n      eval(code);\n    } catch (e) {\n      Yanfly.Util.displayError(e, code,\n        'CUSTOM STATE ' + stateId + ' CODE ERROR');",
            "    var code = state.customEffectEval[type];\n    try {\n      value = (new Function('value', 'stateId', 'type', 'state', 'attacker', 'defender', 'a', 'b', 'user', 'target', 'origin', 's', 'v', code + '; return value;')).call(this, value, stateId, type, state, attacker, defender, a, b, user, target, origin, s, v);\n    } catch (e) {\n      Yanfly.Util.displayError(e, code,\n        'CUSTOM STATE ' + stateId + ' CODE ERROR');",
        ),
    ],
    "js/plugins/YEP_X_CriticalControl.js": [
        (
            "    var code = item.critRate;\n    try {\n      eval(code);",
            "    var code = item.critRate;\n    try {\n      rate = (new Function('item', 'a', 'b', 'user', 'subject', 'target', 's', 'v', 'rate', 'bonus', code + '; return rate;')).call(this, item, a, b, user, subject, target, s, v, rate, bonus);",
        ),
        (
            "    var code = item.critMult;\n    try {\n      eval(code);",
            "    var code = item.critMult;\n    try {\n      value = (new Function('value', 'baseDamage', 'target', 'item', 'a', 'b', 'user', 'subject', 's', 'v', 'bonus', code + '; return value;')).call(this, value, baseDamage, target, item, a, b, user, subject, s, v, bonus);",
        ),
        (
            "    var code = item.flatCrit;\n    try {\n      eval(code);",
            "    var code = item.flatCrit;\n    try {\n      value = (new Function('value', 'baseDamage', 'target', 'item', 'a', 'b', 'user', 'subject', 's', 'v', 'bonus', code + '; return value;')).call(this, value, baseDamage, target, item, a, b, user, subject, s, v, bonus);",
        ),
    ],
    "js/plugins/YEP_ItemSynthesis.js": [
        (
            "      eval(code);",
            "      (new Function('item', 's', 'v', code)).call(this, item, s, v);",
        ),
    ],
    "js/plugins/YEP_StatusMenuCore.js": [
        (
            "var array = eval('Yanfly.Param.ColorParam' + paramId + 'Gauge').split(' ');",
            "var array = (Yanfly.Param['ColorParam' + paramId + 'Gauge'] || '').split(' ');",
        ),
    ],
    "js/plugins/Olivia_OctoBattle.js": [
        (
            "var x = Math.round(eval(Olivia.OctoBattle.SideBattleUI.ActorPositionFormulaX));",
            "var x = Math.round((new Function('index', 'return (' + Olivia.OctoBattle.SideBattleUI.ActorPositionFormulaX + ');')).call(this, index));",
        ),
        (
            "var y = Math.round(eval(Olivia.OctoBattle.SideBattleUI.ActorPositionFormulaY));",
            "var y = Math.round((new Function('index', 'x', 'return (' + Olivia.OctoBattle.SideBattleUI.ActorPositionFormulaY + ');')).call(this, index, x));",
        ),
        (
            "x = Math.round(eval(Olivia.OctoBattle.SideBattleUI.EnemyPositionFormulaX));",
            "x = Math.round((new Function('x', 'y', 'return (' + Olivia.OctoBattle.SideBattleUI.EnemyPositionFormulaX + ');')).call(this, x, y));",
        ),
        (
            "y = Math.round(eval(Olivia.OctoBattle.SideBattleUI.EnemyPositionFormulaY));",
            "y = Math.round((new Function('x', 'y', 'return (' + Olivia.OctoBattle.SideBattleUI.EnemyPositionFormulaY + ');')).call(this, x, y));",
        ),
    ],
    "js/plugins/HIME_DisabledChoiceConditions.js": [
        (
            "$gameMessage.disableChoice(num, eval(formula));",
            "$gameMessage.disableChoice(num, (new Function('return (' + formula + ');')).call(this));",
        ),
    ],
    "js/plugins/HIME_ConditionalChoiceText.js": [
        (
            "if (eval(formula)) {",
            "if ((new Function('return (' + formula + ');')).call(this)) {",
        ),
    ],
}


_PARAM_IDENT_RE = re.compile(r"^'([A-Za-z_$][A-Za-z0-9_$]*)'\s*,\s*")


def _cache_new_function(expr: str) -> str:
    """Rewrite `(new Function('p1', 'p2', body))` -> `__mvFn('p1,p2', body)`."""
    needle = "(new Function("
    out = []
    pos = 0
    while True:
        idx = expr.find(needle, pos)
        if idx == -1:
            out.append(expr[pos:])
            break
        out.append(expr[pos:idx])
        # Find the matching `))` that closes `(new Function(...))`
        start_args = idx + len(needle)
        depth = 2
        i = start_args
        in_str = None
        while i < len(expr) and depth > 0:
            ch = expr[i]
            if in_str:
                if ch == "\\" and i + 1 < len(expr):
                    i += 2
                    continue
                if ch == in_str:
                    in_str = None
            else:
                if ch in ("'", '"'):
                    in_str = ch
                elif ch == "(":
                    depth += 1
                elif ch == ")":
                    depth -= 1
            i += 1
        # args_str is everything inside `new Function(...)`
        args_str = expr[start_args : i - 2]
        params = []
        rest = args_str
        while True:
            m = _PARAM_IDENT_RE.match(rest)
            if not m:
                break
            params.append(m.group(1))
            rest = rest[m.end() :]
        params_key = ",".join(params)
        out.append(f"__mvFn('{params_key}', {rest})")
        pos = i
    return "".join(out)


class PatchError(RuntimeError):
    """An expected lexical eval() site was not found in the game source."""


def apply_patches(rel, code):
    """Rewrite the lexical eval() sites of `rel`, returning (code, count).

    Every pattern listed for a file MUST match. A silently skipped pattern
    would leave an eval() to be compiled as indirect (global-scope) by Static
    Hermes, which only fails at runtime -- possibly hours into a playthrough --
    so an unmatched pattern fails the build instead.
    """
    if rel == "js/rpg_objects.js":
        patches, replace_all = RPG_OBJECTS_PATCHES, False
    else:
        patches, replace_all = PLUGIN_EVAL_PATCHES.get(rel), True
        if not patches:
            return code, 0
        code = code.replace("\r\n", "\n")

    # Longest pattern first: some patterns are supersets of others (e.g. the
    # value-returning Game_Action.customEffectEval site is also matched by the
    # shorter void customEffectEval pattern). Applying the most specific one
    # first keeps a general pattern from clobbering a site that needs the
    # specific replacement, regardless of the order they are listed in.
    applied = 0
    missing = []
    for old, new in sorted(patches, key=lambda p: len(p[0]), reverse=True):
        hits = code.count(old)
        if not hits:
            missing.append(old)
            continue
        code = code.replace(old, _cache_new_function(new), -1 if replace_all else 1)
        applied += hits if replace_all else 1

    if missing:
        detail = "\n".join(f"    - {m}" for m in missing)
        raise PatchError(
            f"{rel}: {len(missing)} of {len(patches)} eval() patterns did not match.\n"
            f"The game source differs from Fear & Hunger v1.4.1, or a pattern is stale:\n{detail}"
        )
    return code, applied
