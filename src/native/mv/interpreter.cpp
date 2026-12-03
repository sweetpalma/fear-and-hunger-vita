#include "mv/interpreter.h"

#include "hermes/bindings_internal.h"
#include "hermes/runtime.h"
#include "platform/platform.h"

#include <jsi/jsi.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace mv {

namespace jsi = facebook::jsi;
using mv_jsi::bind_fn;
using mv_jsi::to_bool;
using mv_jsi::to_i32;
using mv_jsi::to_num;
using mv_jsi::to_str;

namespace {

constexpr int kMaxFreezeCount = 100000;
constexpr size_t kMaxCompiledLists = 1024;

inline uint64_t pack_self_switch_key(int map_id, int event_id, const std::string& ch) {
	if (ch.size() != 1) return 0;
	char c = ch[0];
	uint64_t code = 0;
	if (c >= 'A' && c <= 'D') code = static_cast<uint64_t>(c - 'A' + 1);
	else return 0;
	return (static_cast<uint64_t>(map_id & 0xFFFFF) << 24) |
		   (static_cast<uint64_t>(event_id & 0xFFFFF) << 4) |
		   code;
}

inline jsi::Object get_prop_obj(jsi::Runtime& rt, const jsi::Object& obj, const jsi::PropNameID& prop) {
	return obj.getProperty(rt, prop).asObject(rt);
}

inline jsi::Value call_prop(jsi::Runtime& rt, const jsi::Object& obj, const jsi::PropNameID& prop) {
	return obj.getProperty(rt, prop).asObject(rt).asFunction(rt).callWithThis(rt, obj);
}

inline jsi::Value call_prop(jsi::Runtime& rt, const jsi::Object& obj, const jsi::PropNameID& prop, const jsi::Value& a0) {
	return obj.getProperty(rt, prop).asObject(rt).asFunction(rt).callWithThis(rt, obj, a0);
}

inline jsi::Object get_global_obj(jsi::Runtime& rt, const char* name) {
	return rt.global().getPropertyAsObject(rt, name);
}

inline jsi::Value call_method(jsi::Runtime& rt, const jsi::Object& obj, const char* name) {
	return obj.getPropertyAsFunction(rt, name).callWithThis(rt, obj);
}

inline jsi::Value call_method(jsi::Runtime& rt, const jsi::Object& obj, const char* name, const jsi::Value& a0) {
	return obj.getPropertyAsFunction(rt, name).callWithThis(rt, obj, a0);
}

inline jsi::Value call_method(jsi::Runtime& rt, const jsi::Object& obj, const char* name, const jsi::Value& a0, const jsi::Value& a1) {
	return obj.getPropertyAsFunction(rt, name).callWithThis(rt, obj, a0, a1);
}

inline jsi::Value call_method(jsi::Runtime& rt, const jsi::Object& obj, const char* name, const jsi::Value& a0, const jsi::Value& a1, const jsi::Value& a2) {
	return obj.getPropertyAsFunction(rt, name).callWithThis(rt, obj, a0, a1, a2);
}

inline jsi::Value call_method(jsi::Runtime& rt, const jsi::Object& obj, const char* name, const jsi::Value* args, size_t count) {
	return obj.getPropertyAsFunction(rt, name).callWithThis(rt, obj, args, count);
}

inline jsi::Value arr_get(jsi::Runtime& rt, const jsi::Object& arr, int idx) {
	return arr.asArray(rt).getValueAtIndex(rt, static_cast<size_t>(idx));
}

inline int arr_i32(jsi::Runtime& rt, const jsi::Object& arr, int idx, int def = 0) {
	jsi::Array a = arr.asArray(rt);
	if (idx < 0 || static_cast<size_t>(idx) >= a.size(rt)) return def;
	return to_i32(rt, a.getValueAtIndex(rt, static_cast<size_t>(idx)), def);
}

inline double arr_num(jsi::Runtime& rt, const jsi::Object& arr, int idx, double def = 0.0) {
	jsi::Array a = arr.asArray(rt);
	if (idx < 0 || static_cast<size_t>(idx) >= a.size(rt)) return def;
	return to_num(rt, a.getValueAtIndex(rt, static_cast<size_t>(idx)), def);
}

inline bool arr_bool(jsi::Runtime& rt, const jsi::Object& arr, int idx) {
	jsi::Array a = arr.asArray(rt);
	if (idx < 0 || static_cast<size_t>(idx) >= a.size(rt)) return false;
	return to_bool(rt, a.getValueAtIndex(rt, static_cast<size_t>(idx)));
}

inline std::string arr_str(jsi::Runtime& rt, const jsi::Object& arr, int idx) {
	jsi::Array a = arr.asArray(rt);
	if (idx < 0 || static_cast<size_t>(idx) >= a.size(rt)) return {};
	return to_str(rt, a.getValueAtIndex(rt, static_cast<size_t>(idx)));
}

inline int random_int(int max_val) {
	if (max_val <= 0) return 0;
	return std::rand() % max_val;
}

inline bool is_scene_changing(jsi::Runtime& rt) {
	jsi::Object sm = get_global_obj(rt, "SceneManager");
	return to_bool(rt, call_method(rt, sm, "isSceneChanging"));
}

inline bool is_in_battle(jsi::Runtime& rt) {
	jsi::Object gp = get_global_obj(rt, "$gameParty");
	return to_bool(rt, call_method(rt, gp, "inBattle"));
}

inline bool is_message_busy(jsi::Runtime& rt) {
	jsi::Object gm = get_global_obj(rt, "$gameMessage");
	return to_bool(rt, call_method(rt, gm, "isBusy"));
}

} // namespace

struct GameInterpreter::PropCache {
	jsi::PropNameID _list;
	jsi::PropNameID _index;
	jsi::PropNameID _indent;
	jsi::PropNameID _params;
	jsi::PropNameID _branch;
	jsi::PropNameID _mapId;
	jsi::PropNameID _eventId;
	jsi::PropNameID _waitCount;
	jsi::PropNameID _waitMode;
	jsi::PropNameID _childInterpreter;
	jsi::PropNameID code;
	jsi::PropNameID indent;
	jsi::PropNameID parameters;
	jsi::PropNameID updateChild;
	jsi::PropNameID updateWaitMode;
	jsi::PropNameID terminate;
	jsi::PropNameID isSceneChanging;
	jsi::PropNameID SceneManager;
	jsi::PropNameID gameSwitches;
	jsi::PropNameID gameVariables;
	jsi::PropNameID gameSelfSwitches;
	jsi::PropNameID gameActors;
	jsi::PropNameID gameParty;
	jsi::PropNameID _actors;
	jsi::PropNameID _classId;
	jsi::PropNameID _name;
	jsi::PropNameID _skills;
	jsi::PropNameID _equips;
	jsi::PropNameID _states;
	jsi::PropNameID _dataClass;
	jsi::PropNameID _itemId;
	jsi::PropNameID _characterName;
	jsi::PropNameID _characterIndex;
	jsi::PropNameID _faceName;
	jsi::PropNameID _faceIndex;
	jsi::PropNameID _battlerName;
	jsi::PropNameID addedSkills;
	jsi::PropNameID actor;
	jsi::PropNameID value;
	jsi::PropNameID setValue;

	explicit PropCache(jsi::Runtime& rt)
		: _list(jsi::PropNameID::forAscii(rt, "_list")),
		  _index(jsi::PropNameID::forAscii(rt, "_index")),
		  _indent(jsi::PropNameID::forAscii(rt, "_indent")),
		  _params(jsi::PropNameID::forAscii(rt, "_params")),
		  _branch(jsi::PropNameID::forAscii(rt, "_branch")),
		  _mapId(jsi::PropNameID::forAscii(rt, "_mapId")),
		  _eventId(jsi::PropNameID::forAscii(rt, "_eventId")),
		  _waitCount(jsi::PropNameID::forAscii(rt, "_waitCount")),
		  _waitMode(jsi::PropNameID::forAscii(rt, "_waitMode")),
		  _childInterpreter(jsi::PropNameID::forAscii(rt, "_childInterpreter")),
		  code(jsi::PropNameID::forAscii(rt, "code")),
		  indent(jsi::PropNameID::forAscii(rt, "indent")),
		  parameters(jsi::PropNameID::forAscii(rt, "parameters")),
		  updateChild(jsi::PropNameID::forAscii(rt, "updateChild")),
		  updateWaitMode(jsi::PropNameID::forAscii(rt, "updateWaitMode")),
		  terminate(jsi::PropNameID::forAscii(rt, "terminate")),
		  isSceneChanging(jsi::PropNameID::forAscii(rt, "isSceneChanging")),
		  SceneManager(jsi::PropNameID::forAscii(rt, "SceneManager")),
		  gameSwitches(jsi::PropNameID::forAscii(rt, "$gameSwitches")),
		  gameVariables(jsi::PropNameID::forAscii(rt, "$gameVariables")),
		  gameSelfSwitches(jsi::PropNameID::forAscii(rt, "$gameSelfSwitches")),
		  gameActors(jsi::PropNameID::forAscii(rt, "$gameActors")),
		  gameParty(jsi::PropNameID::forAscii(rt, "$gameParty")),
		  _actors(jsi::PropNameID::forAscii(rt, "_actors")),
		  _classId(jsi::PropNameID::forAscii(rt, "_classId")),
		  _name(jsi::PropNameID::forAscii(rt, "_name")),
		  _skills(jsi::PropNameID::forAscii(rt, "_skills")),
		  _equips(jsi::PropNameID::forAscii(rt, "_equips")),
		  _states(jsi::PropNameID::forAscii(rt, "_states")),
		  _dataClass(jsi::PropNameID::forAscii(rt, "_dataClass")),
		  _itemId(jsi::PropNameID::forAscii(rt, "_itemId")),
		  _characterName(jsi::PropNameID::forAscii(rt, "_characterName")),
		  _characterIndex(jsi::PropNameID::forAscii(rt, "_characterIndex")),
		  _faceName(jsi::PropNameID::forAscii(rt, "_faceName")),
		  _faceIndex(jsi::PropNameID::forAscii(rt, "_faceIndex")),
		  _battlerName(jsi::PropNameID::forAscii(rt, "_battlerName")),
		  addedSkills(jsi::PropNameID::forAscii(rt, "addedSkills")),
		  actor(jsi::PropNameID::forAscii(rt, "actor")),
		  value(jsi::PropNameID::forAscii(rt, "value")),
		  setValue(jsi::PropNameID::forAscii(rt, "setValue")) {}
};

GameInterpreter::GameInterpreter() = default;
GameInterpreter::~GameInterpreter() = default;

void GameInterpreter::shutdown_jsi() {
	props_.reset();
}

// =========================================================================
// State management & mirrors
// =========================================================================

void GameInterpreter::reset_state() {
	// Only clear mutable state mirrors; compiled_lists_ holds immutable static event JSON
	// and must survive new-game/load resets so cached JS list._mvLid IDs stay valid.
	clear_switches_and_vars();
}

void GameInterpreter::clear_switches_and_vars() {
	switches_.clear();
	switch_known_.clear();
	vars_num_.clear();
	vars_state_.clear();
	self_switches_.clear();
	actors_.clear();
}

void GameInterpreter::invalidate_actor(int actor_id) {
	if (actor_id > 0 && static_cast<size_t>(actor_id) < actors_.size()) {
		actors_[actor_id].known = false;
	}
}

void GameInterpreter::invalidate_all_actors() {
	for (auto& a : actors_) {
		a.known = false;
	}
}

void GameInterpreter::clear_compiled_lists() {
	compiled_lists_.clear();
	// Keep next_list_id_ monotonic so evicted JS list._mvLid values can never collide
	// with newly compiled lists.
}

void GameInterpreter::set_plugin_override(int code) {
	if (code >= 0 && code < 704) {
		plugin_overridden_[code] = 1;
	}
}

bool GameInterpreter::is_plugin_overridden(int code) const {
	return (code >= 0 && code < 704) && plugin_overridden_[code] != 0;
}

void GameInterpreter::set_switch(int id, bool val) {
	if (id <= 0 || id > 65535) return;
	size_t idx = static_cast<size_t>(id);
	if (idx >= switches_.size()) {
		switches_.resize(idx + 64, 0);
		switch_known_.resize(idx + 64, 0);
	}
	switches_[idx] = val ? 1 : 0;
	switch_known_[idx] = 1;
}

void GameInterpreter::set_variable(int id, double val, bool is_num) {
	if (id <= 0 || id > 65535) return;
	size_t idx = static_cast<size_t>(id);
	if (idx >= vars_num_.size()) {
		vars_num_.resize(idx + 64, 0.0);
		vars_state_.resize(idx + 64, 0);
	}
	if (is_num) {
		vars_num_[idx] = val;
		vars_state_[idx] = 1;
	} else {
		vars_num_[idx] = 0.0;
		vars_state_[idx] = 2;
	}
}

void GameInterpreter::set_self_switch(int map_id, int event_id, const std::string& ch, bool val) {
	uint64_t k = pack_self_switch_key(map_id, event_id, ch);
	if (k != 0) {
		self_switches_[k] = val;
	}
}

const GameInterpreter::ActorMirror& GameInterpreter::get_actor_mirror(jsi::Runtime& rt, int actor_id) {
	static const ActorMirror kEmpty{};
	if (actor_id <= 0 || actor_id > 4096) return kEmpty;
	size_t idx = static_cast<size_t>(actor_id);
	if (idx >= actors_.size()) {
		actors_.resize(idx + 16);
	}
	ActorMirror& am = actors_[idx];
	if (am.known) return am;

	am.known = true;
	am.exists = false;
	am.in_party = false;
	am.class_id = 0;
	am.name.clear();
	am.skills.clear();
	am.weapons.clear();
	am.armors.clear();
	am.states.clear();

	const PropCache& P = *props_;
	jsi::Object ga = get_prop_obj(rt, rt.global(), P.gameActors);
	jsi::Value av = call_prop(rt, ga, P.actor, jsi::Value(actor_id));
	if (!av.isObject()) return am;

	jsi::Object act = av.asObject(rt);
	am.exists = true;
	am.class_id = to_i32(rt, act.getProperty(rt, P._classId), 0);
	am.name = to_str(rt, act.getProperty(rt, P._name));

	// Party membership via $gameParty._actors (avoids allocating members() array)
	jsi::Object gp = get_prop_obj(rt, rt.global(), P.gameParty);
	jsi::Value pa = gp.getProperty(rt, P._actors);
	if (pa.isObject()) {
		jsi::Array arr = pa.asObject(rt).asArray(rt);
		size_t n = arr.size(rt);
		for (size_t i = 0; i < n; ++i) {
			if (to_i32(rt, arr.getValueAtIndex(rt, i), -1) == actor_id) {
				am.in_party = true;
				break;
			}
		}
	}

	// States (_states)
	jsi::Value sv = act.getProperty(rt, P._states);
	if (sv.isObject()) {
		jsi::Array arr = sv.asObject(rt).asArray(rt);
		size_t n = arr.size(rt);
		am.states.reserve(n);
		for (size_t i = 0; i < n; ++i) {
			am.states.push_back(to_i32(rt, arr.getValueAtIndex(rt, i), 0));
		}
	}

	// Skills (_skills + addedSkills())
	jsi::Value skv = act.getProperty(rt, P._skills);
	if (skv.isObject()) {
		jsi::Array arr = skv.asObject(rt).asArray(rt);
		size_t n = arr.size(rt);
		am.skills.reserve(n);
		for (size_t i = 0; i < n; ++i) {
			am.skills.push_back(to_i32(rt, arr.getValueAtIndex(rt, i), 0));
		}
	}
	jsi::Value asv = call_prop(rt, act, P.addedSkills);
	if (asv.isObject()) {
		jsi::Array arr = asv.asObject(rt).asArray(rt);
		size_t n = arr.size(rt);
		for (size_t i = 0; i < n; ++i) {
			am.skills.push_back(to_i32(rt, arr.getValueAtIndex(rt, i), 0));
		}
	}

	// Equips (_equips -> Game_Item {_dataClass, _itemId})
	jsi::Value eqv = act.getProperty(rt, P._equips);
	if (eqv.isObject()) {
		jsi::Array arr = eqv.asObject(rt).asArray(rt);
		size_t n = arr.size(rt);
		for (size_t i = 0; i < n; ++i) {
			jsi::Value item_v = arr.getValueAtIndex(rt, i);
			if (!item_v.isObject()) continue;
			jsi::Object item = item_v.asObject(rt);
			int item_id = to_i32(rt, item.getProperty(rt, P._itemId), 0);
			if (item_id <= 0) continue;
			std::string dc = to_str(rt, item.getProperty(rt, P._dataClass));
			if (dc == "weapon") am.weapons.push_back(item_id);
			else if (dc == "armor") am.armors.push_back(item_id);
		}
	}

	return am;
}

bool GameInterpreter::get_switch(jsi::Runtime& rt, int id) {
	if (id <= 0) return false;
	size_t idx = static_cast<size_t>(id);
	if (idx < switch_known_.size() && switch_known_[idx]) {
		return switches_[idx] != 0;
	}
	jsi::Object gs = get_global_obj(rt, "$gameSwitches");
	bool val = to_bool(rt, call_method(rt, gs, "value", jsi::Value(id)));
	set_switch(id, val);
	return val;
}

double GameInterpreter::get_variable_num(jsi::Runtime& rt, int id, bool& is_num) {
	if (id <= 0) {
		is_num = true;
		return 0.0;
	}
	size_t idx = static_cast<size_t>(id);
	if (idx < vars_state_.size()) {
		if (vars_state_[idx] == 1) {
			is_num = true;
			return vars_num_[idx];
		}
		if (vars_state_[idx] == 2) {
			is_num = false;
			return 0.0;
		}
	}
	jsi::Object gv = get_global_obj(rt, "$gameVariables");
	jsi::Value v = call_method(rt, gv, "value", jsi::Value(id));
	if (v.isNumber()) {
		double d = v.getNumber();
		set_variable(id, d, true);
		is_num = true;
		return d;
	}
	set_variable(id, 0.0, false);
	is_num = false;
	return 0.0;
}

bool GameInterpreter::get_self_switch(jsi::Runtime& rt, int map_id, int event_id, const std::string& ch) {
	uint64_t k = pack_self_switch_key(map_id, event_id, ch);
	if (k != 0) {
		auto it = self_switches_.find(k);
		if (it != self_switches_.end()) return it->second;
	}
	jsi::Object gss = get_global_obj(rt, "$gameSelfSwitches");
	jsi::Array key(rt, 3);
	key.setValueAtIndex(rt, 0, jsi::Value(map_id));
	key.setValueAtIndex(rt, 1, jsi::Value(event_id));
	key.setValueAtIndex(rt, 2, jsi::String::createFromUtf8(rt, ch));
	bool val = to_bool(rt, call_method(rt, gss, "value", jsi::Value(std::move(key))));
	if (k != 0) self_switches_[k] = val;
	return val;
}

void GameInterpreter::write_switch(jsi::Runtime& rt, int id, bool val) {
	if (id <= 0) return;
	size_t idx = static_cast<size_t>(id);
	if (idx < switch_known_.size() && switch_known_[idx] && (switches_[idx] != 0) == val) {
		return; // Unchanged: avoid JSI call
	}
	set_switch(id, val);
	jsi::Object gs = get_global_obj(rt, "$gameSwitches");
	call_method(rt, gs, "setValue", jsi::Value(id), jsi::Value(val));
}

void GameInterpreter::write_variable(jsi::Runtime& rt, int id, const jsi::Value& val) {
	if (id <= 0) return;
	if (val.isNumber()) {
		double floored = std::floor(val.getNumber());
		size_t idx = static_cast<size_t>(id);
		if (idx < vars_state_.size() && vars_state_[idx] == 1 && vars_num_[idx] == floored) {
			return; // Unchanged: avoid JSI call
		}
		set_variable(id, floored, true);
		jsi::Object gv = get_global_obj(rt, "$gameVariables");
		call_method(rt, gv, "setValue", jsi::Value(id), jsi::Value(floored));
	} else {
		set_variable(id, 0.0, false);
		jsi::Object gv = get_global_obj(rt, "$gameVariables");
		call_method(rt, gv, "setValue", jsi::Value(id), val);
	}
}

void GameInterpreter::write_self_switch(jsi::Runtime& rt, int map_id, int event_id, const std::string& ch, bool val) {
	uint64_t k = pack_self_switch_key(map_id, event_id, ch);
	if (k != 0) {
		auto it = self_switches_.find(k);
		if (it != self_switches_.end() && it->second == val) {
			return; // Unchanged
		}
		self_switches_[k] = val;
	}
	jsi::Object gss = get_global_obj(rt, "$gameSelfSwitches");
	jsi::Array key(rt, 3);
	key.setValueAtIndex(rt, 0, jsi::Value(map_id));
	key.setValueAtIndex(rt, 1, jsi::Value(event_id));
	key.setValueAtIndex(rt, 2, jsi::String::createFromUtf8(rt, ch));
	call_method(rt, gss, "setValue", jsi::Value(std::move(key)), jsi::Value(val));
}

// =========================================================================
// Bytecode compiler
// =========================================================================

int GameInterpreter::compile_list(jsi::Runtime& rt, const jsi::Object& list_obj) {
	if (compiled_lists_.size() >= kMaxCompiledLists) {
		compiled_lists_.clear();
	}
	jsi::Array arr = list_obj.asArray(rt);
	size_t n = arr.size(rt);
	CompiledList cl;
	cl.id = next_list_id_++;
	cl.cmds.resize(n);

	std::unordered_map<std::string, int32_t> label_map;

	for (size_t i = 0; i < n; ++i) {
		jsi::Value elem = arr.getValueAtIndex(rt, i);
		if (!elem.isObject()) continue;
		jsi::Object cmd = elem.asObject(rt);
		CompiledCmd& cc = cl.cmds[i];
		cc.code = static_cast<int16_t>(to_i32(rt, cmd.getProperty(rt, "code"), 0));
		cc.indent = static_cast<int16_t>(to_i32(rt, cmd.getProperty(rt, "indent"), 0));
		cc.skip_to = static_cast<int32_t>(i);
		cc.jump_to = -1;

		// Pre-unpack parameters for hot commands
		if (cc.code == 111 || cc.code == 117 || cc.code == 118 || cc.code == 119 ||
			cc.code == 121 || cc.code == 122 || cc.code == 123 || cc.code == 124 ||
			cc.code == 230 || cc.code == 402) {
			jsi::Value pv = cmd.getProperty(rt, "parameters");
			if (pv.isObject()) {
				jsi::Array p = pv.asObject(rt).asArray(rt);
				size_t pn = p.size(rt);
				auto get_i = [&](size_t k) -> int32_t {
					return k < pn ? to_i32(rt, p.getValueAtIndex(rt, k), 0) : 0;
				};
				if (cc.code == 118 || cc.code == 119) {
					if (pn > 0) cc.s0 = to_str(rt, p.getValueAtIndex(rt, 0));
					if (cc.code == 118 && label_map.find(cc.s0) == label_map.end()) {
						label_map[cc.s0] = static_cast<int32_t>(i);
					}
				} else if (cc.code == 123) {
					if (pn > 0) cc.s0 = to_str(rt, p.getValueAtIndex(rt, 0));
					cc.p1 = get_i(1);
				} else if (cc.code == 111) {
					cc.p0 = get_i(0);
					if (cc.p0 == 2) {
						if (pn > 1) cc.s0 = to_str(rt, p.getValueAtIndex(rt, 1));
						cc.p2 = get_i(2);
					} else {
						cc.p1 = get_i(1);
						cc.p2 = get_i(2);
						if (cc.p0 == 1 && cc.p2 == 0 && pn > 3) {
							jsi::Value v3 = p.getValueAtIndex(rt, 3);
							if (v3.isNumber()) {
								double d = v3.getNumber();
								if (std::floor(d) == d && d >= -2147483648.0 && d <= 2147483647.0) {
									cc.p3 = static_cast<int32_t>(d);
								} else {
									cc.flags |= CMD_FLAG_P3_NON_INT;
								}
							} else {
								cc.flags |= CMD_FLAG_P3_NON_INT;
							}
						} else {
							cc.p3 = get_i(3);
						}
						cc.p4 = get_i(4);
					}
				} else if (cc.code == 122) {
					cc.p0 = get_i(0);
					cc.p1 = get_i(1);
					cc.p2 = get_i(2);
					cc.p3 = get_i(3);
					if (cc.p3 == 0 && pn > 4) {
						jsi::Value v4 = p.getValueAtIndex(rt, 4);
						if (v4.isNumber()) {
							double d = v4.getNumber();
							if (std::floor(d) == d && d >= -2147483648.0 && d <= 2147483647.0) {
								cc.p4 = static_cast<int32_t>(d);
							} else {
								cc.flags |= CMD_FLAG_P4_NON_INT;
							}
						} else {
							cc.flags |= CMD_FLAG_P4_NON_INT;
						}
					} else {
						cc.p4 = get_i(4);
					}
				} else {
					cc.p0 = get_i(0);
					cc.p1 = get_i(1);
					cc.p2 = get_i(2);
				}
			}
		}
	}

	// Precompute O(1) skip_to for every command
	for (size_t i = 0; i < n; ++i) {
		int16_t ind = cl.cmds[i].indent;
		size_t j = i;
		while (j + 1 < n && cl.cmds[j + 1].indent > ind) {
			++j;
		}
		cl.cmds[i].skip_to = static_cast<int32_t>(j);
	}

	// Precompute O(1) jump targets for 413 (Repeat Above), 113 (Break Loop), 119 (Jump to Label)
	for (size_t i = 0; i < n; ++i) {
		CompiledCmd& cc = cl.cmds[i];
		if (cc.code == 413) {
			int32_t j = static_cast<int32_t>(i) - 1;
			while (j >= 0 && cl.cmds[j].indent != cc.indent) {
				--j;
			}
			cc.jump_to = (j >= 0) ? j : 0;
		} else if (cc.code == 113) {
			int depth = 0;
			int32_t j = static_cast<int32_t>(i);
			while (j + 1 < static_cast<int32_t>(n)) {
				++j;
				if (cl.cmds[j].code == 112) {
					++depth;
				} else if (cl.cmds[j].code == 413 && cl.cmds[j].indent < cc.indent) {
					if (depth > 0) --depth;
					else break;
				}
			}
			cc.jump_to = j;
		} else if (cc.code == 119) {
			auto it = label_map.find(cc.s0);
			cc.jump_to = (it != label_map.end()) ? it->second : -1;
		}
	}

	int id = cl.id;
	compiled_lists_.emplace(id, std::move(cl));
	return id;
}

// =========================================================================
// Context helpers
// =========================================================================

void GameInterpreter::skip_branch(ExecCtx& ctx, const CompiledCmd* cc) {
	if (cc) {
		ctx.index = cc->skip_to;
		ctx.dirty_index = true;
		return;
	}
	jsi::Array arr = ctx.list_arr.asArray(ctx.rt);
	while (ctx.index + 1 < ctx.list_len) {
		jsi::Object next = arr.getValueAtIndex(ctx.rt, static_cast<size_t>(ctx.index + 1)).asObject(ctx.rt);
		if (to_i32(ctx.rt, next.getProperty(ctx.rt, "indent"), 0) > ctx.indent) {
			ctx.index++;
		} else {
			break;
		}
	}
	ctx.dirty_index = true;
}

void GameInterpreter::jump_to(ExecCtx& ctx, int target_index) {
	int last_index = ctx.index;
	int start_index = std::min(target_index, last_index);
	int end_index = std::max(target_index, last_index);
	int indent = ctx.indent;
	if (ctx.compiled) {
		for (int i = start_index; i <= end_index && i < ctx.list_len; ++i) {
			int new_indent = ctx.compiled->cmds[i].indent;
			if (new_indent != indent) {
				set_branch(ctx, indent, jsi::Value::null());
				indent = new_indent;
			}
		}
	} else {
		jsi::Array arr = ctx.list_arr.asArray(ctx.rt);
		for (int i = start_index; i <= end_index && i < ctx.list_len; ++i) {
			int new_indent = to_i32(ctx.rt, arr.getValueAtIndex(ctx.rt, static_cast<size_t>(i)).asObject(ctx.rt).getProperty(ctx.rt, "indent"), 0);
			if (new_indent != indent) {
				set_branch(ctx, indent, jsi::Value::null());
				indent = new_indent;
			}
		}
	}
	ctx.index = target_index;
	ctx.dirty_index = true;
}

int GameInterpreter::next_event_code(ExecCtx& ctx) {
	int next = ctx.index + 1;
	if (next >= ctx.list_len) return 0;
	if (ctx.compiled) return ctx.compiled->cmds[next].code;
	jsi::Value v = ctx.list_arr.asArray(ctx.rt).getValueAtIndex(ctx.rt, static_cast<size_t>(next));
	if (!v.isObject()) return 0;
	return to_i32(ctx.rt, v.asObject(ctx.rt).getProperty(ctx.rt, "code"), 0);
}

jsi::Object GameInterpreter::params_at(ExecCtx& ctx, int idx) {
	jsi::Object cmd = ctx.list_arr.asArray(ctx.rt).getValueAtIndex(ctx.rt, static_cast<size_t>(idx)).asObject(ctx.rt);
	return cmd.getPropertyAsObject(ctx.rt, "parameters");
}

jsi::Object GameInterpreter::current_params(ExecCtx& ctx) {
	return params_at(ctx, ctx.index);
}

void GameInterpreter::set_wait_mode(ExecCtx& ctx, const char* mode) {
	ctx.interp.setProperty(ctx.rt, "_waitMode", jsi::String::createFromUtf8(ctx.rt, mode));
	ctx.wait_mode_set = true;
}

void GameInterpreter::flush_branches(ExecCtx& ctx) {
	if (!ctx.any_branch_dirty) return;
	jsi::Object branch = ctx.interp.getPropertyAsObject(ctx.rt, "_branch");
	char key[16];
	for (int i = 0; i < 32; ++i) {
		if (!ctx.branch_dirty[i]) continue;
		ctx.branch_dirty[i] = 0;
		std::snprintf(key, sizeof(key), "%d", i);
		if (ctx.branch_state[i] == 1) branch.setProperty(ctx.rt, key, jsi::Value(false));
		else if (ctx.branch_state[i] == 2) branch.setProperty(ctx.rt, key, jsi::Value(true));
		else if (ctx.branch_state[i] == 3) branch.setProperty(ctx.rt, key, jsi::Value::null());
	}
	ctx.any_branch_dirty = false;
}

void GameInterpreter::set_branch(ExecCtx& ctx, int indent, const jsi::Value& val) {
	if (indent >= 0 && indent < 32) {
		if (val.isBool()) {
			ctx.branch_state[indent] = val.getBool() ? 2 : 1;
			ctx.branch_dirty[indent] = 1;
			ctx.any_branch_dirty = true;
			return;
		}
		if (val.isNull()) {
			ctx.branch_state[indent] = 3;
			ctx.branch_dirty[indent] = 1;
			ctx.any_branch_dirty = true;
			return;
		}
		ctx.branch_state[indent] = 0;
		ctx.branch_dirty[indent] = 0;
	}
	jsi::Object branch = ctx.interp.getPropertyAsObject(ctx.rt, "_branch");
	char key[16];
	std::snprintf(key, sizeof(key), "%d", indent);
	branch.setProperty(ctx.rt, key, val);
}

jsi::Value GameInterpreter::get_branch(ExecCtx& ctx, int indent) {
	if (indent >= 0 && indent < 32) {
		uint8_t st = ctx.branch_state[indent];
		if (st == 1) return jsi::Value(false);
		if (st == 2) return jsi::Value(true);
		if (st == 3) return jsi::Value::null();
	}
	jsi::Object branch = ctx.interp.getPropertyAsObject(ctx.rt, "_branch");
	char key[16];
	std::snprintf(key, sizeof(key), "%d", indent);
	return branch.getProperty(ctx.rt, key);
}

jsi::Value GameInterpreter::get_character(ExecCtx& ctx, int param) {
	// Delegate to interp.character(param) so plugins like HIME_GuestFollowers work.
	return call_method(ctx.rt, ctx.interp, "character", jsi::Value(param));
}

double GameInterpreter::operate_value(ExecCtx& ctx, int operation, int operand_type, int operand) {
	double value = 0.0;
	if (operand_type == 0) {
		value = static_cast<double>(operand);
	} else {
		bool is_num = false;
		value = get_variable_num(ctx.rt, operand, is_num);
		if (!is_num) {
			jsi::Object gv = get_global_obj(ctx.rt, "$gameVariables");
			value = to_num(ctx.rt, call_method(ctx.rt, gv, "value", jsi::Value(operand)), 0.0);
		}
	}
	return (operation == 0) ? value : -value;
}

double GameInterpreter::game_data_operand(ExecCtx& ctx, int type, int p1, int p2) {
	// Delegate to interp.gameDataOperand so plugins like YEP_ItemCore work identically.
	return to_num(ctx.rt, call_method(ctx.rt, ctx.interp, "gameDataOperand",
									  jsi::Value(type), jsi::Value(p1), jsi::Value(p2)), 0.0);
}

void GameInterpreter::operate_variable(ExecCtx& ctx, int var_id, int op_type, const jsi::Value& val) {
	if (op_type == 0) {
		write_variable(ctx.rt, var_id, val);
		return;
	}
	bool is_num = false;
	double old_val = get_variable_num(ctx.rt, var_id, is_num);
	if (!is_num) {
		jsi::Object gv = get_global_obj(ctx.rt, "$gameVariables");
		old_val = to_num(ctx.rt, call_method(ctx.rt, gv, "value", jsi::Value(var_id)), 0.0);
	}
	double v = to_num(ctx.rt, val, 0.0);
	double res = 0.0;
	switch (op_type) {
	case 1: res = old_val + v; break;
	case 2: res = old_val - v; break;
	case 3: res = old_val * v; break;
	case 4: res = (v != 0.0) ? (old_val / v) : 0.0; break;
	case 5: res = (v != 0.0) ? std::fmod(old_val, v) : 0.0; break;
	default: res = v; break;
	}
	if (!std::isfinite(res)) res = 0.0;
	write_variable(ctx.rt, var_id, jsi::Value(res));
}

void GameInterpreter::change_hp(ExecCtx& ctx, jsi::Object& target, double value, bool allow_death) {
	if (!to_bool(ctx.rt, call_method(ctx.rt, target, "isAlive"))) return;
	if (!allow_death) {
		double hp = to_num(ctx.rt, target.getProperty(ctx.rt, "hp"), 0.0);
		if (hp <= -value) {
			value = 1.0 - hp;
		}
	}
	call_method(ctx.rt, target, "gainHp", jsi::Value(value));
	if (to_bool(ctx.rt, call_method(ctx.rt, target, "isDead"))) {
		call_method(ctx.rt, target, "performCollapse");
	}
}

std::vector<jsi::Object> GameInterpreter::collect_actors_ex(ExecCtx& ctx, int p1, int p2) {
	std::vector<jsi::Object> out;
	int actor_id = p2;
	if (p1 != 0) {
		bool is_num = false;
		actor_id = static_cast<int>(get_variable_num(ctx.rt, p2, is_num));
		if (!is_num) {
			jsi::Object gv = get_global_obj(ctx.rt, "$gameVariables");
			actor_id = to_i32(ctx.rt, call_method(ctx.rt, gv, "value", jsi::Value(p2)), 0);
		}
	}
	if (actor_id == 0) {
		jsi::Object gp = get_global_obj(ctx.rt, "$gameParty");
		jsi::Array members = call_method(ctx.rt, gp, "members").asObject(ctx.rt).asArray(ctx.rt);
		size_t n = members.size(ctx.rt);
		out.reserve(n);
		for (size_t i = 0; i < n; ++i) {
			jsi::Value m = members.getValueAtIndex(ctx.rt, i);
			if (m.isObject()) out.push_back(m.asObject(ctx.rt));
		}
	} else {
		jsi::Object ga = get_global_obj(ctx.rt, "$gameActors");
		jsi::Value av = call_method(ctx.rt, ga, "actor", jsi::Value(actor_id));
		if (av.isObject()) out.push_back(av.asObject(ctx.rt));
	}
	return out;
}

std::vector<jsi::Object> GameInterpreter::collect_enemies(ExecCtx& ctx, int idx) {
	std::vector<jsi::Object> out;
	jsi::Object gt = get_global_obj(ctx.rt, "$gameTroop");
	jsi::Array members = call_method(ctx.rt, gt, "members").asObject(ctx.rt).asArray(ctx.rt);
	size_t n = members.size(ctx.rt);
	if (idx < 0) {
		out.reserve(n);
		for (size_t i = 0; i < n; ++i) {
			jsi::Value m = members.getValueAtIndex(ctx.rt, i);
			if (m.isObject()) out.push_back(m.asObject(ctx.rt));
		}
	} else if (static_cast<size_t>(idx) < n) {
		jsi::Value m = members.getValueAtIndex(ctx.rt, static_cast<size_t>(idx));
		if (m.isObject()) out.push_back(m.asObject(ctx.rt));
	}
	return out;
}

std::vector<jsi::Object> GameInterpreter::collect_battlers(ExecCtx& ctx, int p1, int p2) {
	if (!is_in_battle(ctx.rt)) return {};
	if (p1 == 0) return collect_enemies(ctx, p2);
	return collect_actors_ex(ctx, 0, p2);
}

void GameInterpreter::setup_choices(ExecCtx& ctx, const jsi::Object& params) {
	// Delegate to interp.setupChoices so DreamX_ChoiceHelp / HIME_LargeChoices work.
	// Sync _index as well as _indent: HIME_LargeChoices reads this._list[this._index]!
	ctx.interp.setProperty(ctx.rt, "_index", jsi::Value(ctx.index));
	ctx.interp.setProperty(ctx.rt, "_indent", jsi::Value(ctx.indent));
	call_method(ctx.rt, ctx.interp, "setupChoices", jsi::Value(ctx.rt, params));
	ctx.index = to_i32(ctx.rt, ctx.interp.getProperty(ctx.rt, "_index"), ctx.index);
}

void GameInterpreter::setup_num_input(ExecCtx& ctx, const jsi::Object& params) {
	jsi::Object gm = get_global_obj(ctx.rt, "$gameMessage");
	call_method(ctx.rt, gm, "setNumberInput",
				jsi::Value(arr_i32(ctx.rt, params, 0)),
				jsi::Value(arr_i32(ctx.rt, params, 1)));
}

void GameInterpreter::setup_item_choice(ExecCtx& ctx, const jsi::Object& params) {
	jsi::Object gm = get_global_obj(ctx.rt, "$gameMessage");
	int item_type = arr_i32(ctx.rt, params, 1, 2);
	if (item_type == 0) item_type = 2;
	call_method(ctx.rt, gm, "setItemChoice",
				jsi::Value(arr_i32(ctx.rt, params, 0)),
				jsi::Value(item_type));
}

bool GameInterpreter::delegate_to_js(ExecCtx& ctx, int code) {
	flush_branches(ctx);
	ctx.interp.setProperty(ctx.rt, "_index", jsi::Value(ctx.index));
	ctx.interp.setProperty(ctx.rt, "_indent", jsi::Value(ctx.indent));
	ctx.interp.setProperty(ctx.rt, "_params", current_params(ctx));
	char name[24];
	std::snprintf(name, sizeof(name), "command%d", code);
	jsi::Value fnVal = ctx.interp.getProperty(ctx.rt, name);
	bool cont = true;
	if (fnVal.isObject() && fnVal.asObject(ctx.rt).isFunction(ctx.rt)) {
		jsi::Value ret = fnVal.asObject(ctx.rt).asFunction(ctx.rt).callWithThis(ctx.rt, ctx.interp);
		cont = to_bool(ctx.rt, ret);
	}
	// Reload potentially mutated interpreter fields
	ctx.index = to_i32(ctx.rt, ctx.interp.getProperty(ctx.rt, "_index"), ctx.index);
	ctx.wait_count = to_i32(ctx.rt, ctx.interp.getProperty(ctx.rt, "_waitCount"), ctx.wait_count);
	jsi::Value wm = ctx.interp.getProperty(ctx.rt, "_waitMode");
	if (wm.isString() && !wm.asString(ctx.rt).utf8(ctx.rt).empty()) {
		ctx.wait_mode_set = true;
	}
	ctx.dirty_index = false;
	return cont;
}

// =========================================================================
// Full RPG Maker MV 112-command native dispatcher
// =========================================================================

bool GameInterpreter::dispatch_command(ExecCtx& ctx, int code, const CompiledCmd* cc) {
	// No-op / continuation / end-marker codes
	if (code == 0 || code == 401 || code == 404 || code == 405 ||
		code == 408 || code == 412 || code == 505 || code == 604 ||
		code == 605 || code == 655) {
		return true;
	}

	// If a plugin overrode this commandNNN on Game_Interpreter.prototype, delegate cleanly.
	if (is_plugin_overridden(code)) {
		ctx.check_scene_change = true;
		return delegate_to_js(ctx, code);
	}

	jsi::Runtime& rt = ctx.rt;

	switch (code) {
	// =====================================================================
	// Messages & Input (101..105, 402, 403)
	// =====================================================================

	// 101: Show Text
	case 101: {
		if (!is_message_busy(rt)) {
			jsi::Object p = current_params(ctx);
			jsi::Object gm = get_global_obj(rt, "$gameMessage");
			call_method(rt, gm, "setFaceImage", arr_get(rt, p, 0), arr_get(rt, p, 1));
			call_method(rt, gm, "setBackground", arr_get(rt, p, 2));
			call_method(rt, gm, "setPositionType", arr_get(rt, p, 3));
			while (next_event_code(ctx) == 401) {
				ctx.index++;
				jsi::Object tp = current_params(ctx);
				call_method(rt, gm, "add", arr_get(rt, tp, 0));
			}
			int nxt = next_event_code(ctx);
			if (nxt == 102) {
				ctx.index++;
				setup_choices(ctx, current_params(ctx));
			} else if (nxt == 103) {
				ctx.index++;
				setup_num_input(ctx, current_params(ctx));
			} else if (nxt == 104) {
				ctx.index++;
				setup_item_choice(ctx, current_params(ctx));
			}
			ctx.index++;
			ctx.dirty_index = true;
			set_wait_mode(ctx, "message");
		}
		return false;
	}

	// 102: Show Choices
	case 102: {
		if (!is_message_busy(rt)) {
			setup_choices(ctx, current_params(ctx));
			ctx.index++;
			ctx.dirty_index = true;
			set_wait_mode(ctx, "message");
		}
		return false;
	}

	// 402: When [**]
	case 402: {
		int expected = cc ? cc->p0 : arr_i32(rt, current_params(ctx), 0);
		jsi::Value bv = get_branch(ctx, ctx.indent);
		if (!bv.isNumber() || static_cast<int>(bv.getNumber()) != expected) {
			skip_branch(ctx, cc);
		}
		return true;
	}

	// 403: When Cancel
	case 403: {
		jsi::Value bv = get_branch(ctx, ctx.indent);
		if (bv.isNumber() && bv.getNumber() >= 0.0) {
			skip_branch(ctx, cc);
		}
		return true;
	}

	// 103: Input Number
	case 103: {
		if (!is_message_busy(rt)) {
			setup_num_input(ctx, current_params(ctx));
			ctx.index++;
			ctx.dirty_index = true;
			set_wait_mode(ctx, "message");
		}
		return false;
	}

	// 104: Select Item
	case 104: {
		if (!is_message_busy(rt)) {
			setup_item_choice(ctx, current_params(ctx));
			ctx.index++;
			ctx.dirty_index = true;
			set_wait_mode(ctx, "message");
		}
		return false;
	}

	// 105: Show Scrolling Text
	case 105: {
		if (!is_message_busy(rt)) {
			jsi::Object p = current_params(ctx);
			jsi::Object gm = get_global_obj(rt, "$gameMessage");
			call_method(rt, gm, "setScroll", arr_get(rt, p, 0), arr_get(rt, p, 1));
			while (next_event_code(ctx) == 405) {
				ctx.index++;
				jsi::Object tp = current_params(ctx);
				call_method(rt, gm, "add", arr_get(rt, tp, 0));
			}
			ctx.index++;
			ctx.dirty_index = true;
			set_wait_mode(ctx, "message");
		}
		return false;
	}

	// =====================================================================
	// Flow Control (108, 111, 411, 112, 413, 113, 115, 117, 118, 119)
	// =====================================================================

	// 108: Comment
	case 108: {
		while (next_event_code(ctx) == 408) {
			ctx.index++;
		}
		return true;
	}

	// 111: Conditional Branch (all 14 condition types 0..13)
	case 111: {
		bool result = false;
		int cond_type = cc ? cc->p0 : arr_i32(rt, current_params(ctx), 0);

		switch (cond_type) {
		case 0: { // Switch (0 JSI calls when mirrored)
			int sw_id = cc ? cc->p1 : arr_i32(rt, current_params(ctx), 1);
			int want_on = cc ? cc->p2 : arr_i32(rt, current_params(ctx), 2);
			result = (get_switch(rt, sw_id) == (want_on == 0));
			break;
		}
		case 1: { // Variable (0 JSI calls when numeric & mirrored)
			int var_id = cc ? cc->p1 : arr_i32(rt, current_params(ctx), 1);
			int cmp_type = cc ? cc->p2 : arr_i32(rt, current_params(ctx), 2);
			int op = cc ? cc->p4 : arr_i32(rt, current_params(ctx), 4);
			bool is_num1 = false;
			double v1 = get_variable_num(rt, var_id, is_num1);
			bool fast_num = is_num1 && !(cc && (cc->flags & CMD_FLAG_P3_NON_INT));
			double v2 = 0.0;
			if (fast_num) {
				if (cmp_type == 0) {
					v2 = cc ? static_cast<double>(cc->p3) : arr_num(rt, current_params(ctx), 3);
				} else {
					int var2_id = cc ? cc->p3 : arr_i32(rt, current_params(ctx), 3);
					bool is_num2 = false;
					v2 = get_variable_num(rt, var2_id, is_num2);
					if (!is_num2) fast_num = false;
				}
			}
			if (fast_num) {
				switch (op) {
				case 0: result = (v1 == v2); break;
				case 1: result = (v1 >= v2); break;
				case 2: result = (v1 <= v2); break;
				case 3: result = (v1 >  v2); break;
				case 4: result = (v1 <  v2); break;
				case 5: result = (v1 != v2); break;
				}
			} else {
				// Fallback for string/non-numeric variables
				jsi::Object p = current_params(ctx);
				jsi::Object gv = get_global_obj(rt, "$gameVariables");
				jsi::Value jv1 = call_method(rt, gv, "value", jsi::Value(var_id));
				jsi::Value jv2 = (cmp_type == 0)
					? arr_get(rt, p, 3)
					: call_method(rt, gv, "value", arr_get(rt, p, 3));
				if (op == 0) result = jsi::Value::strictEquals(rt, jv1, jv2);
				else if (op == 5) result = !jsi::Value::strictEquals(rt, jv1, jv2);
				else {
					double d1 = to_num(rt, jv1, 0.0);
					double d2 = to_num(rt, jv2, 0.0);
					switch (op) {
					case 1: result = (d1 >= d2); break;
					case 2: result = (d1 <= d2); break;
					case 3: result = (d1 >  d2); break;
					case 4: result = (d1 <  d2); break;
					}
				}
			}
			break;
		}
		case 2: { // Self Switch (0 JSI calls when mirrored)
			if (ctx.event_id > 0) {
				std::string ch = cc ? cc->s0 : arr_str(rt, current_params(ctx), 1);
				int want_on = cc ? cc->p2 : arr_i32(rt, current_params(ctx), 2);
				result = (get_self_switch(rt, ctx.map_id, ctx.event_id, ch) == (want_on == 0));
			}
			break;
		}
		case 3: { // Timer
			jsi::Object gt = get_global_obj(rt, "$gameTimer");
			if (to_bool(rt, call_method(rt, gt, "isWorking"))) {
				int sec = to_i32(rt, call_method(rt, gt, "seconds"), 0);
				int target = cc ? cc->p1 : arr_i32(rt, current_params(ctx), 1);
				int op = cc ? cc->p2 : arr_i32(rt, current_params(ctx), 2);
				result = (op == 0) ? (sec >= target) : (sec <= target);
			}
			break;
		}
		case 4: { // Actor (0 JSI calls when mirrored)
			int actor_id = cc ? cc->p1 : arr_i32(rt, current_params(ctx), 1);
			int sub = cc ? cc->p2 : arr_i32(rt, current_params(ctx), 2);
			const ActorMirror& am = get_actor_mirror(rt, actor_id);
			if (am.exists) {
				switch (sub) {
				case 0: // In the Party
					result = am.in_party;
					break;
				case 1: // Name
					result = (am.name == arr_str(rt, current_params(ctx), 3));
					break;
				case 2: // Class
					result = (am.class_id == (cc ? cc->p3 : arr_i32(rt, current_params(ctx), 3)));
					break;
				case 3: { // Skill
					int sid = cc ? cc->p3 : arr_i32(rt, current_params(ctx), 3);
					result = std::find(am.skills.begin(), am.skills.end(), sid) != am.skills.end();
					break;
				}
				case 4: { // Weapon
					int wid = cc ? cc->p3 : arr_i32(rt, current_params(ctx), 3);
					result = std::find(am.weapons.begin(), am.weapons.end(), wid) != am.weapons.end();
					break;
				}
				case 5: { // Armor
					int aid = cc ? cc->p3 : arr_i32(rt, current_params(ctx), 3);
					result = std::find(am.armors.begin(), am.armors.end(), aid) != am.armors.end();
					break;
				}
				case 6: { // State
					int stid = cc ? cc->p3 : arr_i32(rt, current_params(ctx), 3);
					result = std::find(am.states.begin(), am.states.end(), stid) != am.states.end();
					break;
				}
				}
			}
			break;
		}
		case 5: { // Enemy
			int eidx = cc ? cc->p1 : arr_i32(rt, current_params(ctx), 1);
			int sub = cc ? cc->p2 : arr_i32(rt, current_params(ctx), 2);
			jsi::Object gt = get_global_obj(rt, "$gameTroop");
			jsi::Array members = call_method(rt, gt, "members").asObject(rt).asArray(rt);
			if (eidx >= 0 && static_cast<size_t>(eidx) < members.size(rt)) {
				jsi::Value ev = members.getValueAtIndex(rt, static_cast<size_t>(eidx));
				if (ev.isObject()) {
					jsi::Object enemy = ev.asObject(rt);
					if (sub == 0) {
						result = to_bool(rt, call_method(rt, enemy, "isAlive"));
					} else if (sub == 1) {
						int stid = cc ? cc->p3 : arr_i32(rt, current_params(ctx), 3);
						result = to_bool(rt, call_method(rt, enemy, "isStateAffected", jsi::Value(stid)));
					}
				}
			}
			break;
		}
		case 6: { // Character direction
			int cid = cc ? cc->p1 : arr_i32(rt, current_params(ctx), 1);
			int dir = cc ? cc->p2 : arr_i32(rt, current_params(ctx), 2);
			jsi::Value ch = get_character(ctx, cid);
			if (ch.isObject()) {
				result = (to_i32(rt, call_method(rt, ch.asObject(rt), "direction"), 0) == dir);
			}
			break;
		}
		case 7: { // Gold
			int amount = cc ? cc->p1 : arr_i32(rt, current_params(ctx), 1);
			int op = cc ? cc->p2 : arr_i32(rt, current_params(ctx), 2);
			jsi::Object gp = get_global_obj(rt, "$gameParty");
			double gold = to_num(rt, call_method(rt, gp, "gold"), 0.0);
			if (op == 0) result = (gold >= amount);
			else if (op == 1) result = (gold <= amount);
			else if (op == 2) result = (gold < amount);
			break;
		}
		case 8: { // Item
			int item_id = cc ? cc->p1 : arr_i32(rt, current_params(ctx), 1);
			jsi::Object gp = get_global_obj(rt, "$gameParty");
			jsi::Object di = get_global_obj(rt, "$dataItems");
			result = to_bool(rt, call_method(rt, gp, "hasItem", arr_get(rt, di, item_id)));
			break;
		}
		case 9: { // Weapon
			int wid = cc ? cc->p1 : arr_i32(rt, current_params(ctx), 1);
			bool inc = arr_bool(rt, current_params(ctx), 2);
			jsi::Object gp = get_global_obj(rt, "$gameParty");
			jsi::Object dw = get_global_obj(rt, "$dataWeapons");
			result = to_bool(rt, call_method(rt, gp, "hasItem", arr_get(rt, dw, wid), jsi::Value(inc)));
			break;
		}
		case 10: { // Armor
			int aid = cc ? cc->p1 : arr_i32(rt, current_params(ctx), 1);
			bool inc = arr_bool(rt, current_params(ctx), 2);
			jsi::Object gp = get_global_obj(rt, "$gameParty");
			jsi::Object da = get_global_obj(rt, "$dataArmors");
			result = to_bool(rt, call_method(rt, gp, "hasItem", arr_get(rt, da, aid), jsi::Value(inc)));
			break;
		}
		case 11: { // Button
			jsi::Object p = current_params(ctx);
			jsi::Object inp = get_global_obj(rt, "Input");
			result = to_bool(rt, call_method(rt, inp, "isPressed", arr_get(rt, p, 1)));
			break;
		}
		case 12: { // Script
			jsi::Object p = current_params(ctx);
			ctx.interp.setProperty(rt, "_index", jsi::Value(ctx.index));
			ctx.interp.setProperty(rt, "_indent", jsi::Value(ctx.indent));
			ctx.interp.setProperty(rt, "_params", p);
			result = to_bool(rt, call_method(rt, ctx.interp, "_mvEvalExpr", arr_get(rt, p, 1)));
			ctx.check_scene_change = true;
			break;
		}
		case 13: { // Vehicle
			int vid = cc ? cc->p1 : arr_i32(rt, current_params(ctx), 1);
			jsi::Object gp = get_global_obj(rt, "$gamePlayer");
			jsi::Object gm = get_global_obj(rt, "$gameMap");
			jsi::Value v1 = call_method(rt, gp, "vehicle");
			jsi::Value v2 = call_method(rt, gm, "vehicle", jsi::Value(vid));
			result = jsi::Value::strictEquals(rt, v1, v2);
			break;
		}
		}

		set_branch(ctx, ctx.indent, jsi::Value(result));
		if (!result) {
			skip_branch(ctx, cc);
		}
		return true;
	}

	// 411: Else
	case 411: {
		jsi::Value bv = get_branch(ctx, ctx.indent);
		if (!(bv.isBool() && !bv.getBool())) {
			skip_branch(ctx, cc);
		}
		return true;
	}

	// 112: Loop
	case 112:
		return true;

	// 413: Repeat Above
	case 413: {
		if (cc && cc->jump_to >= 0) {
			ctx.index = cc->jump_to;
		} else {
			jsi::Array arr = ctx.list_arr.asArray(rt);
			do {
				ctx.index--;
			} while (ctx.index > 0 &&
					 to_i32(rt, arr.getValueAtIndex(rt, static_cast<size_t>(ctx.index)).asObject(rt).getProperty(rt, "indent"), 0) != ctx.indent);
		}
		ctx.dirty_index = true;
		return true;
	}

	// 113: Break Loop
	case 113: {
		if (cc && cc->jump_to >= 0) {
			ctx.index = cc->jump_to;
		} else {
			int depth = 0;
			jsi::Array arr = ctx.list_arr.asArray(rt);
			while (ctx.index < ctx.list_len - 1) {
				ctx.index++;
				jsi::Object cmd = arr.getValueAtIndex(rt, static_cast<size_t>(ctx.index)).asObject(rt);
				int c = to_i32(rt, cmd.getProperty(rt, "code"), 0);
				int ind = to_i32(rt, cmd.getProperty(rt, "indent"), 0);
				if (c == 112) depth++;
				if (c == 413 && ind < ctx.indent) {
					if (depth > 0) depth--;
					else break;
				}
			}
		}
		ctx.dirty_index = true;
		return true;
	}

	// 115: Exit Event Processing
	case 115: {
		ctx.index = ctx.list_len;
		ctx.dirty_index = true;
		return true;
	}

	// 117: Common Event
	case 117: {
		int ce_id = cc ? cc->p0 : arr_i32(rt, current_params(ctx), 0);
		jsi::Object dce = get_global_obj(rt, "$dataCommonEvents");
		jsi::Value cev = arr_get(rt, dce, ce_id);
		if (cev.isObject()) {
			jsi::Object ce = cev.asObject(rt);
			jsi::Object gm = get_global_obj(rt, "$gameMap");
			int cur_map = to_i32(rt, call_method(rt, gm, "mapId"), 0);
			int ev_id = (ctx.map_id == cur_map) ? ctx.event_id : 0;
			call_method(rt, ctx.interp, "setupChild", ce.getProperty(rt, "list"), jsi::Value(ev_id));
			ctx.check_scene_change = true;
		}
		return true;
	}

	// 118: Label
	case 118:
		return true;

	// 119: Jump to Label
	case 119: {
		int target = -1;
		if (cc) {
			target = cc->jump_to;
		} else {
			std::string label = arr_str(rt, current_params(ctx), 0);
			jsi::Array arr = ctx.list_arr.asArray(rt);
			for (int i = 0; i < ctx.list_len; ++i) {
				jsi::Object cmd = arr.getValueAtIndex(rt, static_cast<size_t>(i)).asObject(rt);
				if (to_i32(rt, cmd.getProperty(rt, "code"), 0) == 118) {
					if (arr_str(rt, cmd.getPropertyAsObject(rt, "parameters"), 0) == label) {
						target = i;
						break;
					}
				}
			}
		}
		if (target >= 0) {
			jump_to(ctx, target);
			// Vanilla command119 returns undefined (falsy) so executeCommand does not ++index.
			return false;
		}
		return true;
	}

	// =====================================================================
	// Game Progression (121..124)
	// =====================================================================

	// 121: Control Switches
	case 121: {
		int start_id = cc ? cc->p0 : arr_i32(rt, current_params(ctx), 0);
		int end_id = cc ? cc->p1 : arr_i32(rt, current_params(ctx), 1);
		bool val = (cc ? cc->p2 : arr_i32(rt, current_params(ctx), 2)) == 0;
		for (int i = start_id; i <= end_id; ++i) {
			write_switch(rt, i, val);
		}
		return true;
	}

	// 122: Control Variables
	case 122: {
		int start_id = cc ? cc->p0 : arr_i32(rt, current_params(ctx), 0);
		int end_id = cc ? cc->p1 : arr_i32(rt, current_params(ctx), 1);
		int op_type = cc ? cc->p2 : arr_i32(rt, current_params(ctx), 2);
		int operand = cc ? cc->p3 : arr_i32(rt, current_params(ctx), 3);

		if (operand == 2) { // Random
			jsi::Object p = current_params(ctx);
			int lo = arr_i32(rt, p, 4);
			int hi = arr_i32(rt, p, 5);
			int range = hi - lo + 1;
			for (int i = start_id; i <= end_id; ++i) {
				operate_variable(ctx, i, op_type, jsi::Value(lo + random_int(range)));
			}
			return true;
		}

		jsi::Value val = jsi::Value(0);
		switch (operand) {
		case 0: // Constant
			if (cc && !(cc->flags & CMD_FLAG_P4_NON_INT)) {
				val = jsi::Value(cc->p4);
			} else {
				val = arr_get(rt, current_params(ctx), 4);
			}
			break;
		case 1: { // Variable
			int src_id = cc ? cc->p4 : arr_i32(rt, current_params(ctx), 4);
			bool is_num = false;
			double d = get_variable_num(rt, src_id, is_num);
			if (is_num) {
				val = jsi::Value(d);
			} else {
				jsi::Object gv = get_global_obj(rt, "$gameVariables");
				val = call_method(rt, gv, "value", jsi::Value(src_id));
			}
			break;
		}
		case 3: { // Game Data
			jsi::Object p = current_params(ctx);
			val = jsi::Value(game_data_operand(ctx, arr_i32(rt, p, 4), arr_i32(rt, p, 5), arr_i32(rt, p, 6)));
			break;
		}
		case 4: { // Script
			jsi::Object p = current_params(ctx);
			ctx.interp.setProperty(rt, "_index", jsi::Value(ctx.index));
			ctx.interp.setProperty(rt, "_indent", jsi::Value(ctx.indent));
			ctx.interp.setProperty(rt, "_params", p);
			val = call_method(rt, ctx.interp, "_mvEvalExpr", arr_get(rt, p, 4));
			ctx.check_scene_change = true;
			break;
		}
		}

		for (int i = start_id; i <= end_id; ++i) {
			operate_variable(ctx, i, op_type, val);
		}
		return true;
	}

	// 123: Control Self Switch
	case 123: {
		if (ctx.event_id > 0) {
			std::string ch = cc ? cc->s0 : arr_str(rt, current_params(ctx), 0);
			bool val = (cc ? cc->p1 : arr_i32(rt, current_params(ctx), 1)) == 0;
			write_self_switch(rt, ctx.map_id, ctx.event_id, ch, val);
		}
		return true;
	}

	// 124: Control Timer
	case 124: {
		int op = cc ? cc->p0 : arr_i32(rt, current_params(ctx), 0);
		jsi::Object gt = get_global_obj(rt, "$gameTimer");
		if (op == 0) {
			int sec = cc ? cc->p1 : arr_i32(rt, current_params(ctx), 1);
			call_method(rt, gt, "start", jsi::Value(sec * 60));
		} else {
			call_method(rt, gt, "stop");
		}
		return true;
	}

	// =====================================================================
	// Party (125..129)
	// =====================================================================

	// 125: Change Gold
	case 125: {
		jsi::Object p = current_params(ctx);
		double val = operate_value(ctx, arr_i32(rt, p, 0), arr_i32(rt, p, 1), arr_i32(rt, p, 2));
		jsi::Object gp = get_global_obj(rt, "$gameParty");
		call_method(rt, gp, "gainGold", jsi::Value(val));
		return true;
	}

	// 126: Change Items
	case 126: {
		jsi::Object p = current_params(ctx);
		double val = operate_value(ctx, arr_i32(rt, p, 1), arr_i32(rt, p, 2), arr_i32(rt, p, 3));
		jsi::Object gp = get_global_obj(rt, "$gameParty");
		jsi::Object di = get_global_obj(rt, "$dataItems");
		call_method(rt, gp, "gainItem", arr_get(rt, di, arr_i32(rt, p, 0)), jsi::Value(val));
		return true;
	}

	// 127: Change Weapons
	case 127: {
		jsi::Object p = current_params(ctx);
		double val = operate_value(ctx, arr_i32(rt, p, 1), arr_i32(rt, p, 2), arr_i32(rt, p, 3));
		jsi::Object gp = get_global_obj(rt, "$gameParty");
		jsi::Object dw = get_global_obj(rt, "$dataWeapons");
		call_method(rt, gp, "gainItem", arr_get(rt, dw, arr_i32(rt, p, 0)), jsi::Value(val), arr_get(rt, p, 4));
		return true;
	}

	// 128: Change Armors
	case 128: {
		jsi::Object p = current_params(ctx);
		double val = operate_value(ctx, arr_i32(rt, p, 1), arr_i32(rt, p, 2), arr_i32(rt, p, 3));
		jsi::Object gp = get_global_obj(rt, "$gameParty");
		jsi::Object da = get_global_obj(rt, "$dataArmors");
		call_method(rt, gp, "gainItem", arr_get(rt, da, arr_i32(rt, p, 0)), jsi::Value(val), arr_get(rt, p, 4));
		return true;
	}

	// 129: Change Party Member
	case 129: {
		jsi::Object p = current_params(ctx);
		int actor_id = arr_i32(rt, p, 0);
		jsi::Object ga = get_global_obj(rt, "$gameActors");
		jsi::Value av = call_method(rt, ga, "actor", jsi::Value(actor_id));
		if (av.isObject()) {
			jsi::Object gp = get_global_obj(rt, "$gameParty");
			if (arr_i32(rt, p, 1) == 0) {
				if (arr_bool(rt, p, 2)) {
					call_method(rt, av.asObject(rt), "setup", jsi::Value(actor_id));
				}
				call_method(rt, gp, "addActor", jsi::Value(actor_id));
			} else {
				call_method(rt, gp, "removeActor", jsi::Value(actor_id));
			}
		}
		return true;
	}

	// =====================================================================
	// System Settings (132..140)
	// =====================================================================

	// 132: Change Battle BGM
	case 132: {
		jsi::Object gs = get_global_obj(rt, "$gameSystem");
		call_method(rt, gs, "setBattleBgm", arr_get(rt, current_params(ctx), 0));
		return true;
	}

	// 133: Change Victory ME
	case 133: {
		jsi::Object gs = get_global_obj(rt, "$gameSystem");
		call_method(rt, gs, "setVictoryMe", arr_get(rt, current_params(ctx), 0));
		return true;
	}

	// 134: Change Save Access
	case 134: {
		jsi::Object gs = get_global_obj(rt, "$gameSystem");
		call_method(rt, gs, arr_i32(rt, current_params(ctx), 0) == 0 ? "disableSave" : "enableSave");
		return true;
	}

	// 135: Change Menu Access
	case 135: {
		jsi::Object gs = get_global_obj(rt, "$gameSystem");
		call_method(rt, gs, arr_i32(rt, current_params(ctx), 0) == 0 ? "disableMenu" : "enableMenu");
		return true;
	}

	// 136: Change Encounter Disable
	case 136: {
		jsi::Object gs = get_global_obj(rt, "$gameSystem");
		call_method(rt, gs, arr_i32(rt, current_params(ctx), 0) == 0 ? "disableEncounter" : "enableEncounter");
		jsi::Object gp = get_global_obj(rt, "$gamePlayer");
		call_method(rt, gp, "makeEncounterCount");
		return true;
	}

	// 137: Change Formation Access
	case 137: {
		jsi::Object gs = get_global_obj(rt, "$gameSystem");
		call_method(rt, gs, arr_i32(rt, current_params(ctx), 0) == 0 ? "disableFormation" : "enableFormation");
		return true;
	}

	// 138: Change Window Color
	case 138: {
		jsi::Object gs = get_global_obj(rt, "$gameSystem");
		call_method(rt, gs, "setWindowTone", arr_get(rt, current_params(ctx), 0));
		return true;
	}

	// 139: Change Defeat ME
	case 139: {
		jsi::Object gs = get_global_obj(rt, "$gameSystem");
		call_method(rt, gs, "setDefeatMe", arr_get(rt, current_params(ctx), 0));
		return true;
	}

	// 140: Change Vehicle BGM
	case 140: {
		jsi::Object p = current_params(ctx);
		jsi::Object gm = get_global_obj(rt, "$gameMap");
		jsi::Value veh = call_method(rt, gm, "vehicle", arr_get(rt, p, 0));
		if (veh.isObject()) {
			call_method(rt, veh.asObject(rt), "setBgm", arr_get(rt, p, 1));
		}
		return true;
	}

	// =====================================================================
	// Movement (201..206)
	// =====================================================================

	// 201: Transfer Player
	case 201: {
		if (!is_in_battle(rt) && !is_message_busy(rt)) {
			jsi::Object p = current_params(ctx);
			int map_id, x, y;
			if (arr_i32(rt, p, 0) == 0) {
				map_id = arr_i32(rt, p, 1);
				x = arr_i32(rt, p, 2);
				y = arr_i32(rt, p, 3);
			} else {
				bool n1, n2, n3;
				map_id = static_cast<int>(get_variable_num(rt, arr_i32(rt, p, 1), n1));
				x = static_cast<int>(get_variable_num(rt, arr_i32(rt, p, 2), n2));
				y = static_cast<int>(get_variable_num(rt, arr_i32(rt, p, 3), n3));
			}
			jsi::Object gp = get_global_obj(rt, "$gamePlayer");
			jsi::Value args[5] = {
				jsi::Value(map_id), jsi::Value(x), jsi::Value(y),
				arr_get(rt, p, 4), arr_get(rt, p, 5)
			};
			call_method(rt, gp, "reserveTransfer", args, 5);
			set_wait_mode(ctx, "transfer");
			ctx.index++;
			ctx.dirty_index = true;
		}
		return false;
	}

	// 202: Set Vehicle Location
	case 202: {
		jsi::Object p = current_params(ctx);
		int map_id, x, y;
		if (arr_i32(rt, p, 1) == 0) {
			map_id = arr_i32(rt, p, 2);
			x = arr_i32(rt, p, 3);
			y = arr_i32(rt, p, 4);
		} else {
			bool n1, n2, n3;
			map_id = static_cast<int>(get_variable_num(rt, arr_i32(rt, p, 2), n1));
			x = static_cast<int>(get_variable_num(rt, arr_i32(rt, p, 3), n2));
			y = static_cast<int>(get_variable_num(rt, arr_i32(rt, p, 4), n3));
		}
		jsi::Object gm = get_global_obj(rt, "$gameMap");
		jsi::Value veh = call_method(rt, gm, "vehicle", arr_get(rt, p, 0));
		if (veh.isObject()) {
			call_method(rt, veh.asObject(rt), "setLocation",
						jsi::Value(map_id), jsi::Value(x), jsi::Value(y));
		}
		return true;
	}

	// 203: Set Event Location
	case 203: {
		jsi::Object p = current_params(ctx);
		jsi::Value ch = get_character(ctx, arr_i32(rt, p, 0));
		if (ch.isObject()) {
			jsi::Object co = ch.asObject(rt);
			int mode = arr_i32(rt, p, 1);
			if (mode == 0) {
				call_method(rt, co, "locate", arr_get(rt, p, 2), arr_get(rt, p, 3));
			} else if (mode == 1) {
				bool n1, n2;
				double x = get_variable_num(rt, arr_i32(rt, p, 2), n1);
				double y = get_variable_num(rt, arr_i32(rt, p, 3), n2);
				call_method(rt, co, "locate", jsi::Value(x), jsi::Value(y));
			} else {
				jsi::Value ch2 = get_character(ctx, arr_i32(rt, p, 2));
				if (ch2.isObject()) {
					call_method(rt, co, "swap", ch2);
				}
			}
			int dir = arr_i32(rt, p, 4);
			if (dir > 0) {
				call_method(rt, co, "setDirection", jsi::Value(dir));
			}
		}
		return true;
	}

	// 204: Scroll Map
	case 204: {
		if (!is_in_battle(rt)) {
			jsi::Object gm = get_global_obj(rt, "$gameMap");
			if (to_bool(rt, call_method(rt, gm, "isScrolling"))) {
				set_wait_mode(ctx, "scroll");
				return false;
			}
			jsi::Object p = current_params(ctx);
			call_method(rt, gm, "startScroll", arr_get(rt, p, 0), arr_get(rt, p, 1), arr_get(rt, p, 2));
		}
		return true;
	}

	// 205: Set Movement Route
	case 205: {
		jsi::Object gm = get_global_obj(rt, "$gameMap");
		call_method(rt, gm, "refreshIfNeeded");
		jsi::Object p = current_params(ctx);
		jsi::Value ch = get_character(ctx, arr_i32(rt, p, 0));
		ctx.interp.setProperty(rt, "_character", ch);
		if (ch.isObject()) {
			jsi::Value route = arr_get(rt, p, 1);
			call_method(rt, ch.asObject(rt), "forceMoveRoute", route);
			if (route.isObject() && to_bool(rt, route.asObject(rt).getProperty(rt, "wait"))) {
				set_wait_mode(ctx, "route");
			}
		}
		return true;
	}

	// 206: Getting On and Off Vehicles
	case 206: {
		jsi::Object gp = get_global_obj(rt, "$gamePlayer");
		call_method(rt, gp, "getOnOffVehicle");
		return true;
	}

	// =====================================================================
	// Character (211..214, 216, 217)
	// =====================================================================

	// 211: Change Transparency
	case 211: {
		jsi::Object gp = get_global_obj(rt, "$gamePlayer");
		call_method(rt, gp, "setTransparent", jsi::Value(arr_i32(rt, current_params(ctx), 0) == 0));
		return true;
	}

	// 212: Show Animation
	case 212: {
		jsi::Object p = current_params(ctx);
		jsi::Value ch = get_character(ctx, arr_i32(rt, p, 0));
		ctx.interp.setProperty(rt, "_character", ch);
		if (ch.isObject()) {
			call_method(rt, ch.asObject(rt), "requestAnimation", arr_get(rt, p, 1));
			if (arr_bool(rt, p, 2)) {
				set_wait_mode(ctx, "animation");
			}
		}
		return true;
	}

	// 213: Show Balloon Icon
	case 213: {
		jsi::Object p = current_params(ctx);
		jsi::Value ch = get_character(ctx, arr_i32(rt, p, 0));
		ctx.interp.setProperty(rt, "_character", ch);
		if (ch.isObject()) {
			call_method(rt, ch.asObject(rt), "requestBalloon", arr_get(rt, p, 1));
			if (arr_bool(rt, p, 2)) {
				set_wait_mode(ctx, "balloon");
			}
		}
		return true;
	}

	// 214: Erase Event
	case 214: {
		jsi::Object gm = get_global_obj(rt, "$gameMap");
		if (ctx.event_id > 0 && to_i32(rt, call_method(rt, gm, "mapId"), 0) == ctx.map_id) {
			call_method(rt, gm, "eraseEvent", jsi::Value(ctx.event_id));
		}
		return true;
	}

	// 216: Change Player Followers
	case 216: {
		jsi::Object gp = get_global_obj(rt, "$gamePlayer");
		call_method(rt, gp, arr_i32(rt, current_params(ctx), 0) == 0 ? "showFollowers" : "hideFollowers");
		call_method(rt, gp, "refresh");
		return true;
	}

	// 217: Gather Followers
	case 217: {
		if (!is_in_battle(rt)) {
			jsi::Object gp = get_global_obj(rt, "$gamePlayer");
			call_method(rt, gp, "gatherFollowers");
			set_wait_mode(ctx, "gather");
		}
		return true;
	}

	// =====================================================================
	// Screen (221..225)
	// =====================================================================

	// 221: Fadeout Screen
	case 221: {
		if (!is_message_busy(rt)) {
			int spd = to_i32(rt, call_method(rt, ctx.interp, "fadeSpeed"), 24);
			jsi::Object gs = get_global_obj(rt, "$gameScreen");
			call_method(rt, gs, "startFadeOut", jsi::Value(spd));
			ctx.wait_count = spd;
			ctx.index++;
			ctx.dirty_index = true;
		}
		return false;
	}

	// 222: Fadein Screen
	case 222: {
		if (!is_message_busy(rt)) {
			int spd = to_i32(rt, call_method(rt, ctx.interp, "fadeSpeed"), 24);
			jsi::Object gs = get_global_obj(rt, "$gameScreen");
			call_method(rt, gs, "startFadeIn", jsi::Value(spd));
			ctx.wait_count = spd;
			ctx.index++;
			ctx.dirty_index = true;
		}
		return false;
	}

	// 223: Tint Screen
	case 223: {
		jsi::Object p = current_params(ctx);
		jsi::Object gs = get_global_obj(rt, "$gameScreen");
		call_method(rt, gs, "startTint", arr_get(rt, p, 0), arr_get(rt, p, 1));
		if (arr_bool(rt, p, 2)) {
			ctx.wait_count = arr_i32(rt, p, 1);
		}
		return true;
	}

	// 224: Flash Screen
	case 224: {
		jsi::Object p = current_params(ctx);
		jsi::Object gs = get_global_obj(rt, "$gameScreen");
		call_method(rt, gs, "startFlash", arr_get(rt, p, 0), arr_get(rt, p, 1));
		if (arr_bool(rt, p, 2)) {
			ctx.wait_count = arr_i32(rt, p, 1);
		}
		return true;
	}

	// 225: Shake Screen
	case 225: {
		jsi::Object p = current_params(ctx);
		jsi::Object gs = get_global_obj(rt, "$gameScreen");
		call_method(rt, gs, "startShake", arr_get(rt, p, 0), arr_get(rt, p, 1), arr_get(rt, p, 2));
		if (arr_bool(rt, p, 3)) {
			ctx.wait_count = arr_i32(rt, p, 2);
		}
		return true;
	}

	// =====================================================================
	// Timing (230) & Picture / Weather (231..236)
	// =====================================================================

	// 230: Wait
	case 230: {
		ctx.wait_count = cc ? cc->p0 : arr_i32(rt, current_params(ctx), 0);
		return true;
	}

	// 231: Show Picture
	case 231: {
		jsi::Object p = current_params(ctx);
		double x, y;
		if (arr_i32(rt, p, 3) == 0) {
			x = arr_num(rt, p, 4);
			y = arr_num(rt, p, 5);
		} else {
			bool n1, n2;
			x = get_variable_num(rt, arr_i32(rt, p, 4), n1);
			y = get_variable_num(rt, arr_i32(rt, p, 5), n2);
		}
		jsi::Object gs = get_global_obj(rt, "$gameScreen");
		jsi::Value args[9] = {
			arr_get(rt, p, 0), arr_get(rt, p, 1), arr_get(rt, p, 2),
			jsi::Value(x), jsi::Value(y),
			arr_get(rt, p, 6), arr_get(rt, p, 7), arr_get(rt, p, 8), arr_get(rt, p, 9)
		};
		call_method(rt, gs, "showPicture", args, 9);
		return true;
	}

	// 232: Move Picture
	case 232: {
		jsi::Object p = current_params(ctx);
		double x, y;
		if (arr_i32(rt, p, 3) == 0) {
			x = arr_num(rt, p, 4);
			y = arr_num(rt, p, 5);
		} else {
			bool n1, n2;
			x = get_variable_num(rt, arr_i32(rt, p, 4), n1);
			y = get_variable_num(rt, arr_i32(rt, p, 5), n2);
		}
		jsi::Object gs = get_global_obj(rt, "$gameScreen");
		jsi::Value args[9] = {
			arr_get(rt, p, 0), arr_get(rt, p, 2),
			jsi::Value(x), jsi::Value(y),
			arr_get(rt, p, 6), arr_get(rt, p, 7), arr_get(rt, p, 8), arr_get(rt, p, 9), arr_get(rt, p, 10)
		};
		call_method(rt, gs, "movePicture", args, 9);
		if (arr_bool(rt, p, 11)) {
			ctx.wait_count = arr_i32(rt, p, 10);
		}
		return true;
	}

	// 233: Rotate Picture
	case 233: {
		jsi::Object p = current_params(ctx);
		jsi::Object gs = get_global_obj(rt, "$gameScreen");
		call_method(rt, gs, "rotatePicture", arr_get(rt, p, 0), arr_get(rt, p, 1));
		return true;
	}

	// 234: Tint Picture
	case 234: {
		jsi::Object p = current_params(ctx);
		jsi::Object gs = get_global_obj(rt, "$gameScreen");
		call_method(rt, gs, "tintPicture", arr_get(rt, p, 0), arr_get(rt, p, 1), arr_get(rt, p, 2));
		if (arr_bool(rt, p, 3)) {
			ctx.wait_count = arr_i32(rt, p, 2);
		}
		return true;
	}

	// 235: Erase Picture
	case 235: {
		jsi::Object gs = get_global_obj(rt, "$gameScreen");
		call_method(rt, gs, "erasePicture", arr_get(rt, current_params(ctx), 0));
		return true;
	}

	// 236: Set Weather Effect
	case 236: {
		if (!is_in_battle(rt)) {
			jsi::Object p = current_params(ctx);
			jsi::Object gs = get_global_obj(rt, "$gameScreen");
			call_method(rt, gs, "changeWeather", arr_get(rt, p, 0), arr_get(rt, p, 1), arr_get(rt, p, 2));
			if (arr_bool(rt, p, 3)) {
				ctx.wait_count = arr_i32(rt, p, 2);
			}
		}
		return true;
	}

	// =====================================================================
	// Audio & Video (241..246, 249..251, 261)
	// =====================================================================

	// 241: Play BGM
	case 241: {
		jsi::Object am = get_global_obj(rt, "AudioManager");
		call_method(rt, am, "playBgm", arr_get(rt, current_params(ctx), 0));
		return true;
	}

	// 242: Fadeout BGM
	case 242: {
		jsi::Object am = get_global_obj(rt, "AudioManager");
		call_method(rt, am, "fadeOutBgm", arr_get(rt, current_params(ctx), 0));
		return true;
	}

	// 243: Save BGM
	case 243: {
		jsi::Object gs = get_global_obj(rt, "$gameSystem");
		call_method(rt, gs, "saveBgm");
		return true;
	}

	// 244: Resume BGM
	case 244: {
		jsi::Object gs = get_global_obj(rt, "$gameSystem");
		call_method(rt, gs, "replayBgm");
		return true;
	}

	// 245: Play BGS
	case 245: {
		jsi::Object am = get_global_obj(rt, "AudioManager");
		call_method(rt, am, "playBgs", arr_get(rt, current_params(ctx), 0));
		return true;
	}

	// 246: Fadeout BGS
	case 246: {
		jsi::Object am = get_global_obj(rt, "AudioManager");
		call_method(rt, am, "fadeOutBgs", arr_get(rt, current_params(ctx), 0));
		return true;
	}

	// 249: Play ME
	case 249: {
		jsi::Object am = get_global_obj(rt, "AudioManager");
		call_method(rt, am, "playMe", arr_get(rt, current_params(ctx), 0));
		return true;
	}

	// 250: Play SE
	case 250: {
		jsi::Object am = get_global_obj(rt, "AudioManager");
		call_method(rt, am, "playSe", arr_get(rt, current_params(ctx), 0));
		return true;
	}

	// 251: Stop SE
	case 251: {
		jsi::Object am = get_global_obj(rt, "AudioManager");
		call_method(rt, am, "stopSe");
		return true;
	}

	// 261: Play Movie
	case 261: {
		if (!is_message_busy(rt)) {
			std::string name = arr_str(rt, current_params(ctx), 0);
			if (!name.empty()) {
				std::string ext = to_str(rt, call_method(rt, ctx.interp, "videoFileExt"));
				jsi::Object gfx = get_global_obj(rt, "Graphics");
				call_method(rt, gfx, "playVideo", jsi::String::createFromUtf8(rt, "movies/" + name + ext));
				set_wait_mode(ctx, "video");
			}
			ctx.index++;
			ctx.dirty_index = true;
		}
		return false;
	}

	// =====================================================================
	// Map (281..285)
	// =====================================================================

	// 281: Change Map Name Display
	case 281: {
		jsi::Object gm = get_global_obj(rt, "$gameMap");
		call_method(rt, gm, arr_i32(rt, current_params(ctx), 0) == 0 ? "enableNameDisplay" : "disableNameDisplay");
		return true;
	}

	// 282: Change Tileset
	case 282: {
		int ts_id = arr_i32(rt, current_params(ctx), 0);
		jsi::Object dts = get_global_obj(rt, "$dataTilesets");
		jsi::Object tileset = arr_get(rt, dts, ts_id).asObject(rt);
		jsi::Value res_id_val = ctx.interp.getProperty(rt, "_imageReservationId");
		if (!to_bool(rt, res_id_val)) {
			jsi::Object utils = get_global_obj(rt, "Utils");
			res_id_val = call_method(rt, utils, "generateRuntimeId");
			ctx.interp.setProperty(rt, "_imageReservationId", res_id_val);
		}
		jsi::Array names = tileset.getPropertyAsObject(rt, "tilesetNames").asArray(rt);
		jsi::Object im = get_global_obj(rt, "ImageManager");
		bool all_ready = true;
		size_t nn = names.size(rt);
		for (size_t i = 0; i < nn; ++i) {
			jsi::Object bmp = call_method(rt, im, "reserveTileset",
										  names.getValueAtIndex(rt, i),
										  jsi::Value(0),
										  res_id_val).asObject(rt);
			if (!to_bool(rt, call_method(rt, bmp, "isReady"))) {
				all_ready = false;
			}
		}
		if (all_ready) {
			jsi::Object gm = get_global_obj(rt, "$gameMap");
			call_method(rt, gm, "changeTileset", jsi::Value(ts_id));
			call_method(rt, im, "releaseReservation", res_id_val);
			ctx.interp.setProperty(rt, "_imageReservationId", jsi::Value::null());
			return true;
		}
		return false;
	}

	// 283: Change Battle Back
	case 283: {
		jsi::Object p = current_params(ctx);
		jsi::Object gm = get_global_obj(rt, "$gameMap");
		call_method(rt, gm, "changeBattleback", arr_get(rt, p, 0), arr_get(rt, p, 1));
		return true;
	}

	// 284: Change Parallax
	case 284: {
		jsi::Object p = current_params(ctx);
		jsi::Object gm = get_global_obj(rt, "$gameMap");
		jsi::Value args[5] = {
			arr_get(rt, p, 0), arr_get(rt, p, 1), arr_get(rt, p, 2),
			arr_get(rt, p, 3), arr_get(rt, p, 4)
		};
		call_method(rt, gm, "changeParallax", args, 5);
		return true;
	}

	// 285: Get Location Info
	case 285: {
		jsi::Object p = current_params(ctx);
		int x, y;
		if (arr_i32(rt, p, 2) == 0) {
			x = arr_i32(rt, p, 3);
			y = arr_i32(rt, p, 4);
		} else {
			bool n1, n2;
			x = static_cast<int>(get_variable_num(rt, arr_i32(rt, p, 3), n1));
			y = static_cast<int>(get_variable_num(rt, arr_i32(rt, p, 4), n2));
		}
		jsi::Object gm = get_global_obj(rt, "$gameMap");
		int info_type = arr_i32(rt, p, 1);
		jsi::Value val = jsi::Value(0);
		switch (info_type) {
		case 0: val = call_method(rt, gm, "terrainTag", jsi::Value(x), jsi::Value(y)); break;
		case 1: val = call_method(rt, gm, "eventIdXy", jsi::Value(x), jsi::Value(y)); break;
		case 2:
		case 3:
		case 4:
		case 5:
			val = call_method(rt, gm, "tileId", jsi::Value(x), jsi::Value(y), jsi::Value(info_type - 2));
			break;
		default:
			val = call_method(rt, gm, "regionId", jsi::Value(x), jsi::Value(y));
			break;
		}
		write_variable(rt, arr_i32(rt, p, 0), val);
		return true;
	}

	// =====================================================================
	// Scene Control & Battle Branches (301..303, 601..603, 351..354)
	// =====================================================================

	// 301: Battle Processing
	case 301: {
		if (!is_in_battle(rt)) {
			jsi::Object p = current_params(ctx);
			int mode = arr_i32(rt, p, 0);
			int troop_id = 0;
			if (mode == 0) {
				troop_id = arr_i32(rt, p, 1);
			} else if (mode == 1) {
				bool is_num = false;
				troop_id = static_cast<int>(get_variable_num(rt, arr_i32(rt, p, 1), is_num));
			} else {
				jsi::Object gp = get_global_obj(rt, "$gamePlayer");
				troop_id = to_i32(rt, call_method(rt, gp, "makeEncounterTroopId"), 0);
			}
			jsi::Object dt = get_global_obj(rt, "$dataTroops");
			if (to_bool(rt, arr_get(rt, dt, troop_id))) {
				jsi::Object bm = get_global_obj(rt, "BattleManager");
				call_method(rt, bm, "setup", jsi::Value(troop_id), arr_get(rt, p, 2), arr_get(rt, p, 3));
				ctx.interp.setProperty(rt, "_indent", jsi::Value(ctx.indent));
				call_method(rt, ctx.interp, "_mvSetBattleCallback");
				jsi::Object gp = get_global_obj(rt, "$gamePlayer");
				call_method(rt, gp, "makeEncounterCount");
				jsi::Object sm = get_global_obj(rt, "SceneManager");
				call_method(rt, sm, "push", rt.global().getProperty(rt, "Scene_Battle"));
				ctx.check_scene_change = true;
			}
		}
		return true;
	}

	// 601: If Win
	case 601: {
		jsi::Value bv = get_branch(ctx, ctx.indent);
		if (!bv.isNumber() || static_cast<int>(bv.getNumber()) != 0) {
			skip_branch(ctx, cc);
		}
		return true;
	}

	// 602: If Escape
	case 602: {
		jsi::Value bv = get_branch(ctx, ctx.indent);
		if (!bv.isNumber() || static_cast<int>(bv.getNumber()) != 1) {
			skip_branch(ctx, cc);
		}
		return true;
	}

	// 603: If Lose
	case 603: {
		jsi::Value bv = get_branch(ctx, ctx.indent);
		if (!bv.isNumber() || static_cast<int>(bv.getNumber()) != 2) {
			skip_branch(ctx, cc);
		}
		return true;
	}

	// 302: Shop Processing
	case 302: {
		if (!is_in_battle(rt)) {
			jsi::Object p = current_params(ctx);
			std::vector<jsi::Object> goods_vec;
			goods_vec.push_back(current_params(ctx));
			while (next_event_code(ctx) == 605) {
				ctx.index++;
				goods_vec.push_back(current_params(ctx));
			}
			jsi::Array goods(rt, goods_vec.size());
			for (size_t i = 0; i < goods_vec.size(); ++i) {
				goods.setValueAtIndex(rt, i, jsi::Value(rt, goods_vec[i]));
			}
			jsi::Object sm = get_global_obj(rt, "SceneManager");
			call_method(rt, sm, "push", rt.global().getProperty(rt, "Scene_Shop"));
			call_method(rt, sm, "prepareNextScene", jsi::Value(std::move(goods)), arr_get(rt, p, 4));
			ctx.check_scene_change = true;
		}
		return true;
	}

	// 303: Name Input Processing
	case 303: {
		if (!is_in_battle(rt)) {
			jsi::Object p = current_params(ctx);
			int actor_id = arr_i32(rt, p, 0);
			jsi::Object da = get_global_obj(rt, "$dataActors");
			if (to_bool(rt, arr_get(rt, da, actor_id))) {
				jsi::Object sm = get_global_obj(rt, "SceneManager");
				call_method(rt, sm, "push", rt.global().getProperty(rt, "Scene_Name"));
				call_method(rt, sm, "prepareNextScene", jsi::Value(actor_id), arr_get(rt, p, 1));
				ctx.check_scene_change = true;
			}
		}
		return true;
	}

	// 351: Open Menu Screen
	case 351: {
		if (!is_in_battle(rt)) {
			jsi::Object sm = get_global_obj(rt, "SceneManager");
			call_method(rt, sm, "push", rt.global().getProperty(rt, "Scene_Menu"));
			jsi::Object wmc = get_global_obj(rt, "Window_MenuCommand");
			call_method(rt, wmc, "initCommandPosition");
			ctx.check_scene_change = true;
		}
		return true;
	}

	// 352: Open Save Screen
	case 352: {
		if (!is_in_battle(rt)) {
			jsi::Object sm = get_global_obj(rt, "SceneManager");
			call_method(rt, sm, "push", rt.global().getProperty(rt, "Scene_Save"));
			ctx.check_scene_change = true;
		}
		return true;
	}

	// 353: Game Over
	case 353: {
		jsi::Object sm = get_global_obj(rt, "SceneManager");
		call_method(rt, sm, "goto", rt.global().getProperty(rt, "Scene_Gameover"));
		ctx.check_scene_change = true;
		return true;
	}

	// 354: Return to Title Screen
	case 354: {
		jsi::Object sm = get_global_obj(rt, "SceneManager");
		call_method(rt, sm, "goto", rt.global().getProperty(rt, "Scene_Title"));
		ctx.check_scene_change = true;
		return true;
	}

	// =====================================================================
	// Actor Management (311..326)
	// =====================================================================

	// 311: Change HP
	case 311: {
		jsi::Object p = current_params(ctx);
		double val = operate_value(ctx, arr_i32(rt, p, 2), arr_i32(rt, p, 3), arr_i32(rt, p, 4));
		bool allow_death = arr_bool(rt, p, 5);
		auto actors = collect_actors_ex(ctx, arr_i32(rt, p, 0), arr_i32(rt, p, 1));
		for (auto& actor : actors) {
			change_hp(ctx, actor, val, allow_death);
		}
		return true;
	}

	// 312: Change MP
	case 312: {
		jsi::Object p = current_params(ctx);
		double val = operate_value(ctx, arr_i32(rt, p, 2), arr_i32(rt, p, 3), arr_i32(rt, p, 4));
		auto actors = collect_actors_ex(ctx, arr_i32(rt, p, 0), arr_i32(rt, p, 1));
		for (auto& actor : actors) {
			call_method(rt, actor, "gainMp", jsi::Value(val));
		}
		return true;
	}

	// 326: Change TP
	case 326: {
		jsi::Object p = current_params(ctx);
		double val = operate_value(ctx, arr_i32(rt, p, 2), arr_i32(rt, p, 3), arr_i32(rt, p, 4));
		auto actors = collect_actors_ex(ctx, arr_i32(rt, p, 0), arr_i32(rt, p, 1));
		for (auto& actor : actors) {
			call_method(rt, actor, "gainTp", jsi::Value(val));
		}
		return true;
	}

	// 313: Change State
	case 313: {
		jsi::Object p = current_params(ctx);
		int op = arr_i32(rt, p, 2);
		int state_id = arr_i32(rt, p, 3);
		auto actors = collect_actors_ex(ctx, arr_i32(rt, p, 0), arr_i32(rt, p, 1));
		for (auto& actor : actors) {
			bool already_dead = to_bool(rt, call_method(rt, actor, "isDead"));
			if (op == 0) call_method(rt, actor, "addState", jsi::Value(state_id));
			else call_method(rt, actor, "removeState", jsi::Value(state_id));
			if (to_bool(rt, call_method(rt, actor, "isDead")) && !already_dead) {
				call_method(rt, actor, "performCollapse");
			}
			call_method(rt, actor, "clearResult");
		}
		return true;
	}

	// 314: Recover All
	case 314: {
		jsi::Object p = current_params(ctx);
		auto actors = collect_actors_ex(ctx, arr_i32(rt, p, 0), arr_i32(rt, p, 1));
		for (auto& actor : actors) {
			call_method(rt, actor, "recoverAll");
		}
		return true;
	}

	// 315: Change EXP
	case 315: {
		jsi::Object p = current_params(ctx);
		double val = operate_value(ctx, arr_i32(rt, p, 2), arr_i32(rt, p, 3), arr_i32(rt, p, 4));
		jsi::Value show = arr_get(rt, p, 5);
		auto actors = collect_actors_ex(ctx, arr_i32(rt, p, 0), arr_i32(rt, p, 1));
		for (auto& actor : actors) {
			double cur = to_num(rt, call_method(rt, actor, "currentExp"), 0.0);
			call_method(rt, actor, "changeExp", jsi::Value(cur + val), show);
		}
		return true;
	}

	// 316: Change Level
	case 316: {
		jsi::Object p = current_params(ctx);
		double val = operate_value(ctx, arr_i32(rt, p, 2), arr_i32(rt, p, 3), arr_i32(rt, p, 4));
		jsi::Value show = arr_get(rt, p, 5);
		auto actors = collect_actors_ex(ctx, arr_i32(rt, p, 0), arr_i32(rt, p, 1));
		for (auto& actor : actors) {
			double cur = to_num(rt, actor.getProperty(rt, "level"), 1.0);
			call_method(rt, actor, "changeLevel", jsi::Value(cur + val), show);
		}
		return true;
	}

	// 317: Change Parameter
	case 317: {
		jsi::Object p = current_params(ctx);
		int param_id = arr_i32(rt, p, 2);
		double val = operate_value(ctx, arr_i32(rt, p, 3), arr_i32(rt, p, 4), arr_i32(rt, p, 5));
		auto actors = collect_actors_ex(ctx, arr_i32(rt, p, 0), arr_i32(rt, p, 1));
		for (auto& actor : actors) {
			call_method(rt, actor, "addParam", jsi::Value(param_id), jsi::Value(val));
		}
		return true;
	}

	// 318: Change Skill
	case 318: {
		jsi::Object p = current_params(ctx);
		int op = arr_i32(rt, p, 2);
		int skill_id = arr_i32(rt, p, 3);
		auto actors = collect_actors_ex(ctx, arr_i32(rt, p, 0), arr_i32(rt, p, 1));
		for (auto& actor : actors) {
			call_method(rt, actor, op == 0 ? "learnSkill" : "forgetSkill", jsi::Value(skill_id));
		}
		return true;
	}

	// 319: Change Equipment
	case 319: {
		jsi::Object p = current_params(ctx);
		jsi::Object ga = get_global_obj(rt, "$gameActors");
		jsi::Value av = call_method(rt, ga, "actor", arr_get(rt, p, 0));
		if (av.isObject()) {
			call_method(rt, av.asObject(rt), "changeEquipById", arr_get(rt, p, 1), arr_get(rt, p, 2));
		}
		return true;
	}

	// 320: Change Name
	case 320: {
		jsi::Object p = current_params(ctx);
		jsi::Object ga = get_global_obj(rt, "$gameActors");
		jsi::Value av = call_method(rt, ga, "actor", arr_get(rt, p, 0));
		if (av.isObject()) {
			call_method(rt, av.asObject(rt), "setName", arr_get(rt, p, 1));
		}
		return true;
	}

	// 321: Change Class
	case 321: {
		jsi::Object p = current_params(ctx);
		jsi::Object ga = get_global_obj(rt, "$gameActors");
		jsi::Value av = call_method(rt, ga, "actor", arr_get(rt, p, 0));
		int class_id = arr_i32(rt, p, 1);
		jsi::Object dc = get_global_obj(rt, "$dataClasses");
		if (av.isObject() && to_bool(rt, arr_get(rt, dc, class_id))) {
			call_method(rt, av.asObject(rt), "changeClass", jsi::Value(class_id), arr_get(rt, p, 2));
		}
		return true;
	}

	// 322: Change Actor Images
	case 322: {
		jsi::Object p = current_params(ctx);
		const PropCache& P = *props_;
		jsi::Object ga = get_prop_obj(rt, rt.global(), P.gameActors);
		jsi::Value av = call_prop(rt, ga, P.actor, arr_get(rt, p, 0));
		if (av.isObject()) {
			jsi::Object actor = av.asObject(rt);
			jsi::Value p1 = arr_get(rt, p, 1);
			jsi::Value p2 = arr_get(rt, p, 2);
			jsi::Value p3 = arr_get(rt, p, 3);
			jsi::Value p4 = arr_get(rt, p, 4);
			jsi::Value p5 = arr_get(rt, p, 5);
			bool unchanged =
				jsi::Value::strictEquals(rt, actor.getProperty(rt, P._characterName), p1) &&
				jsi::Value::strictEquals(rt, actor.getProperty(rt, P._characterIndex), p2) &&
				jsi::Value::strictEquals(rt, actor.getProperty(rt, P._faceName), p3) &&
				jsi::Value::strictEquals(rt, actor.getProperty(rt, P._faceIndex), p4) &&
				jsi::Value::strictEquals(rt, actor.getProperty(rt, P._battlerName), p5);
			if (unchanged) {
				return true;
			}
			call_method(rt, actor, "setCharacterImage", p1, p2);
			call_method(rt, actor, "setFaceImage", p3, p4);
			call_method(rt, actor, "setBattlerImage", p5);
		}
		jsi::Object gp = get_global_obj(rt, "$gamePlayer");
		call_method(rt, gp, "refresh");
		return true;
	}

	// 323: Change Vehicle Image
	case 323: {
		jsi::Object p = current_params(ctx);
		jsi::Object gm = get_global_obj(rt, "$gameMap");
		jsi::Value veh = call_method(rt, gm, "vehicle", arr_get(rt, p, 0));
		if (veh.isObject()) {
			call_method(rt, veh.asObject(rt), "setImage", arr_get(rt, p, 1), arr_get(rt, p, 2));
		}
		return true;
	}

	// 324: Change Nickname
	case 324: {
		jsi::Object p = current_params(ctx);
		jsi::Object ga = get_global_obj(rt, "$gameActors");
		jsi::Value av = call_method(rt, ga, "actor", arr_get(rt, p, 0));
		if (av.isObject()) {
			call_method(rt, av.asObject(rt), "setNickname", arr_get(rt, p, 1));
		}
		return true;
	}

	// 325: Change Profile
	case 325: {
		jsi::Object p = current_params(ctx);
		jsi::Object ga = get_global_obj(rt, "$gameActors");
		jsi::Value av = call_method(rt, ga, "actor", arr_get(rt, p, 0));
		if (av.isObject()) {
			call_method(rt, av.asObject(rt), "setProfile", arr_get(rt, p, 1));
		}
		return true;
	}

	// =====================================================================
	// Battle Commands (331..337, 339, 340, 342)
	// =====================================================================

	// 331: Change Enemy HP
	case 331: {
		jsi::Object p = current_params(ctx);
		double val = operate_value(ctx, arr_i32(rt, p, 1), arr_i32(rt, p, 2), arr_i32(rt, p, 3));
		bool allow_death = arr_bool(rt, p, 4);
		auto enemies = collect_enemies(ctx, arr_i32(rt, p, 0));
		for (auto& enemy : enemies) {
			change_hp(ctx, enemy, val, allow_death);
		}
		return true;
	}

	// 332: Change Enemy MP
	case 332: {
		jsi::Object p = current_params(ctx);
		double val = operate_value(ctx, arr_i32(rt, p, 1), arr_i32(rt, p, 2), arr_i32(rt, p, 3));
		auto enemies = collect_enemies(ctx, arr_i32(rt, p, 0));
		for (auto& enemy : enemies) {
			call_method(rt, enemy, "gainMp", jsi::Value(val));
		}
		return true;
	}

	// 342: Change Enemy TP
	case 342: {
		jsi::Object p = current_params(ctx);
		double val = operate_value(ctx, arr_i32(rt, p, 1), arr_i32(rt, p, 2), arr_i32(rt, p, 3));
		auto enemies = collect_enemies(ctx, arr_i32(rt, p, 0));
		for (auto& enemy : enemies) {
			call_method(rt, enemy, "gainTp", jsi::Value(val));
		}
		return true;
	}

	// 333: Change Enemy State
	case 333: {
		jsi::Object p = current_params(ctx);
		int op = arr_i32(rt, p, 1);
		int state_id = arr_i32(rt, p, 2);
		auto enemies = collect_enemies(ctx, arr_i32(rt, p, 0));
		for (auto& enemy : enemies) {
			bool already_dead = to_bool(rt, call_method(rt, enemy, "isDead"));
			if (op == 0) call_method(rt, enemy, "addState", jsi::Value(state_id));
			else call_method(rt, enemy, "removeState", jsi::Value(state_id));
			if (to_bool(rt, call_method(rt, enemy, "isDead")) && !already_dead) {
				call_method(rt, enemy, "performCollapse");
			}
			call_method(rt, enemy, "clearResult");
		}
		return true;
	}

	// 334: Enemy Recover All
	case 334: {
		jsi::Object p = current_params(ctx);
		auto enemies = collect_enemies(ctx, arr_i32(rt, p, 0));
		for (auto& enemy : enemies) {
			call_method(rt, enemy, "recoverAll");
		}
		return true;
	}

	// 335: Enemy Appear
	case 335: {
		jsi::Object p = current_params(ctx);
		jsi::Object gt = get_global_obj(rt, "$gameTroop");
		auto enemies = collect_enemies(ctx, arr_i32(rt, p, 0));
		for (auto& enemy : enemies) {
			call_method(rt, enemy, "appear");
			call_method(rt, gt, "makeUniqueNames");
		}
		return true;
	}

	// 336: Enemy Transform
	case 336: {
		jsi::Object p = current_params(ctx);
		jsi::Object gt = get_global_obj(rt, "$gameTroop");
		jsi::Value target_id = arr_get(rt, p, 1);
		auto enemies = collect_enemies(ctx, arr_i32(rt, p, 0));
		for (auto& enemy : enemies) {
			call_method(rt, enemy, "transform", target_id);
			call_method(rt, gt, "makeUniqueNames");
		}
		return true;
	}

	// 337: Show Battle Animation
	case 337: {
		jsi::Object p = current_params(ctx);
		int eidx = arr_bool(rt, p, 2) ? -1 : arr_i32(rt, p, 0);
		jsi::Value anim_id = arr_get(rt, p, 1);
		auto enemies = collect_enemies(ctx, eidx);
		for (auto& enemy : enemies) {
			if (to_bool(rt, call_method(rt, enemy, "isAlive"))) {
				call_method(rt, enemy, "startAnimation", anim_id, jsi::Value(false), jsi::Value(0));
			}
		}
		return true;
	}

	// 339: Force Action
	case 339: {
		jsi::Object p = current_params(ctx);
		jsi::Value skill_id = arr_get(rt, p, 2);
		jsi::Value target_idx = arr_get(rt, p, 3);
		jsi::Object bm = get_global_obj(rt, "BattleManager");
		auto battlers = collect_battlers(ctx, arr_i32(rt, p, 0), arr_i32(rt, p, 1));
		for (auto& b : battlers) {
			if (!to_bool(rt, call_method(rt, b, "isDeathStateAffected"))) {
				call_method(rt, b, "forceAction", skill_id, target_idx);
				call_method(rt, bm, "forceAction", jsi::Value(rt, b));
				set_wait_mode(ctx, "action");
			}
		}
		return true;
	}

	// 340: Abort Battle
	case 340: {
		jsi::Object bm = get_global_obj(rt, "BattleManager");
		call_method(rt, bm, "abort");
		ctx.check_scene_change = true;
		return true;
	}

	// =====================================================================
	// Advanced: Script (355) & Plugin Command (356)
	// =====================================================================

	// 355: Script
	case 355: {
		std::string script = arr_str(rt, current_params(ctx), 0);
		script.push_back('\n');
		while (next_event_code(ctx) == 655) {
			ctx.index++;
			script += arr_str(rt, current_params(ctx), 0);
			script.push_back('\n');
		}
		flush_branches(ctx);
		ctx.interp.setProperty(rt, "_index", jsi::Value(ctx.index));
		ctx.interp.setProperty(rt, "_indent", jsi::Value(ctx.indent));
		call_method(rt, ctx.interp, "_mvEvalScript", jsi::String::createFromUtf8(rt, script));
		// Reload index/wait in case script mutated interpreter state
		ctx.index = to_i32(rt, ctx.interp.getProperty(rt, "_index"), ctx.index);
		ctx.wait_count = to_i32(rt, ctx.interp.getProperty(rt, "_waitCount"), ctx.wait_count);
		{
			jsi::Value wm = ctx.interp.getProperty(rt, "_waitMode");
			if (wm.isString() && !wm.asString(rt).utf8(rt).empty()) {
				ctx.wait_mode_set = true;
			}
		}
		ctx.check_scene_change = true;
		return true;
	}

	// 356: Plugin Command
	case 356: {
		std::string raw = arr_str(rt, current_params(ctx), 0);
		std::vector<std::string> parts;
		size_t pos = 0;
		while (true) {
			size_t sp = raw.find(' ', pos);
			if (sp == std::string::npos) {
				parts.push_back(raw.substr(pos));
				break;
			}
			parts.push_back(raw.substr(pos, sp - pos));
			pos = sp + 1;
		}
		std::string cmd_name = parts.empty() ? std::string() : parts[0];
		size_t argc = parts.size() > 1 ? parts.size() - 1 : 0;
		jsi::Array args_arr(rt, argc);
		for (size_t i = 0; i < argc; ++i) {
			args_arr.setValueAtIndex(rt, i, jsi::String::createFromUtf8(rt, parts[i + 1]));
		}
		flush_branches(ctx);
		ctx.interp.setProperty(rt, "_index", jsi::Value(ctx.index));
		ctx.interp.setProperty(rt, "_indent", jsi::Value(ctx.indent));
		call_method(rt, ctx.interp, "pluginCommand",
					jsi::String::createFromUtf8(rt, cmd_name),
					jsi::Value(std::move(args_arr)));
		ctx.index = to_i32(rt, ctx.interp.getProperty(rt, "_index"), ctx.index);
		ctx.wait_count = to_i32(rt, ctx.interp.getProperty(rt, "_waitCount"), ctx.wait_count);
		{
			jsi::Value wm = ctx.interp.getProperty(rt, "_waitMode");
			if (wm.isString() && !wm.asString(rt).utf8(rt).empty()) {
				ctx.wait_mode_set = true;
			}
		}
		ctx.check_scene_change = true;
		return true;
	}

	// Unknown / custom plugin command code: delegate to JS if present
	default:
		return delegate_to_js(ctx, code);
	}
}

// =========================================================================
// Native execution loops (run / execute_single)
// =========================================================================

int GameInterpreter::run(jsi::Runtime& rt, jsi::Object& interp, int list_id, double deadline_ms) {
	const PropCache& P = *props_;
	jsi::Value list_val = interp.getProperty(rt, P._list);
	if (!list_val.isObject()) return 0;
	jsi::Object list_obj = list_val.asObject(rt);

	const CompiledList* compiled = nullptr;
	if (list_id > 0) {
		auto it = compiled_lists_.find(list_id);
		if (it == compiled_lists_.end()) {
			int new_id = compile_list(rt, list_obj);
			if (new_id > 0) {
				list_obj.setProperty(rt, "_mvLid", jsi::Value(new_id));
				it = compiled_lists_.find(new_id);
			}
		}
		if (it != compiled_lists_.end()) {
			compiled = &it->second;
		}
	}

	int list_len = compiled
		? static_cast<int>(compiled->cmds.size())
		: static_cast<int>(list_obj.asArray(rt).size(rt));

	ExecCtx ctx{ rt, interp, list_obj, compiled };
	ctx.list_len = list_len;
	ctx.index = to_i32(rt, interp.getProperty(rt, P._index), 0);
	ctx.indent = to_i32(rt, interp.getProperty(rt, P._indent), 0);
	ctx.map_id = to_i32(rt, interp.getProperty(rt, P._mapId), 0);
	ctx.event_id = to_i32(rt, interp.getProperty(rt, P._eventId), 0);
	ctx.wait_count = to_i32(rt, interp.getProperty(rt, P._waitCount), 0);

	// Check initial child interpreter & wait state
	jsi::Value child_val = interp.getProperty(rt, P._childInterpreter);
	if (child_val.isObject()) {
		if (to_bool(rt, call_prop(rt, interp, P.updateChild))) return 0;
	}
	if (ctx.wait_count > 0) {
		ctx.wait_count--;
		interp.setProperty(rt, P._waitCount, jsi::Value(ctx.wait_count));
		return 0;
	}
	jsi::Value wm_val = interp.getProperty(rt, P._waitMode);
	if (wm_val.isString() && !wm_val.asString(rt).utf8(rt).empty()) {
		if (to_bool(rt, call_prop(rt, interp, P.updateWaitMode))) return 0;
	}
	{
		jsi::Object sm = get_prop_obj(rt, rt.global(), P.SceneManager);
		if (to_bool(rt, call_prop(rt, sm, P.isSceneChanging))) return 0;
	}

	int executed = 0;
	while (true) {
		if (ctx.index < 0 || ctx.index >= ctx.list_len) {
			interp.setProperty(rt, P._index, jsi::Value(ctx.index));
			call_prop(rt, interp, P.terminate);
			break;
		}

		const CompiledCmd* cc = nullptr;
		int code = 0;
		if (compiled) {
			cc = &compiled->cmds[ctx.index];
			code = cc->code;
			ctx.indent = cc->indent;
		} else {
			jsi::Value cv = list_obj.asArray(rt).getValueAtIndex(rt, static_cast<size_t>(ctx.index));
			if (!cv.isObject()) {
				interp.setProperty(rt, P._index, jsi::Value(ctx.index));
				call_prop(rt, interp, P.terminate);
				break;
			}
			jsi::Object cmd_obj = cv.asObject(rt);
			code = to_i32(rt, cmd_obj.getProperty(rt, P.code), 0);
			ctx.indent = to_i32(rt, cmd_obj.getProperty(rt, P.indent), 0);
		}

		ctx.check_scene_change = false;
		bool cont = dispatch_command(ctx, code, cc);
		if (!cont) {
			break;
		}
		ctx.index++;
		executed++;

		// If command started a child interpreter, run/yield cleanly
		if (code == 117) {
			interp.setProperty(rt, P._index, jsi::Value(ctx.index));
			interp.setProperty(rt, P._indent, jsi::Value(ctx.indent));
			if (to_bool(rt, call_prop(rt, interp, P.updateChild))) break;
		}

		// If command set wait count or wait mode, yield for this frame
		if (ctx.wait_count > 0) {
			ctx.wait_count--;
			break;
		}
		if (ctx.wait_mode_set) {
			ctx.wait_mode_set = false;
			if (to_bool(rt, call_prop(rt, interp, P.updateWaitMode))) break;
		}

		// Only check SceneManager.isSceneChanging() after commands that can change scenes
		if (ctx.check_scene_change) {
			jsi::Object sm = get_prop_obj(rt, rt.global(), P.SceneManager);
			if (to_bool(rt, call_prop(rt, sm, P.isSceneChanging))) break;
		}

		// Deadline check (every 32 commands — pure C++ clock read, zero JSI overhead!)
		if (deadline_ms > 0.0 && (executed & 31) == 0 && platform::now_ms() >= deadline_ms) {
			break;
		}
		if (executed >= kMaxFreezeCount) {
			break;
		}
	}

	// Sync interpreter state back to JS
	flush_branches(ctx);
	interp.setProperty(rt, P._index, jsi::Value(ctx.index));
	interp.setProperty(rt, P._indent, jsi::Value(ctx.indent));
	interp.setProperty(rt, P._waitCount, jsi::Value(ctx.wait_count));
	return executed;
}

bool GameInterpreter::execute_single(jsi::Runtime& rt, jsi::Object& interp, int list_id) {
	jsi::Value list_val = interp.getProperty(rt, "_list");
	if (!list_val.isObject()) return false;
	jsi::Object list_obj = list_val.asObject(rt);

	const CompiledList* compiled = nullptr;
	if (list_id > 0) {
		auto it = compiled_lists_.find(list_id);
		if (it == compiled_lists_.end()) {
			int new_id = compile_list(rt, list_obj);
			if (new_id > 0) {
				list_obj.setProperty(rt, "_mvLid", jsi::Value(new_id));
				it = compiled_lists_.find(new_id);
			}
		}
		if (it != compiled_lists_.end()) {
			compiled = &it->second;
		}
	}

	int list_len = compiled
		? static_cast<int>(compiled->cmds.size())
		: static_cast<int>(list_obj.asArray(rt).size(rt));

	ExecCtx ctx{ rt, interp, list_obj, compiled };
	ctx.list_len = list_len;
	ctx.index = to_i32(rt, interp.getProperty(rt, "_index"), 0);
	ctx.indent = to_i32(rt, interp.getProperty(rt, "_indent"), 0);
	ctx.map_id = to_i32(rt, interp.getProperty(rt, "_mapId"), 0);
	ctx.event_id = to_i32(rt, interp.getProperty(rt, "_eventId"), 0);
	ctx.wait_count = to_i32(rt, interp.getProperty(rt, "_waitCount"), 0);

	if (ctx.index < 0 || ctx.index >= ctx.list_len) {
		call_method(rt, interp, "terminate");
		return true;
	}

	const CompiledCmd* cc = nullptr;
	int code = 0;
	if (compiled) {
		cc = &compiled->cmds[ctx.index];
		code = cc->code;
		ctx.indent = cc->indent;
	} else {
		jsi::Value cv = list_obj.asArray(rt).getValueAtIndex(rt, static_cast<size_t>(ctx.index));
		if (!cv.isObject()) {
			call_method(rt, interp, "terminate");
			return true;
		}
		jsi::Object cmd_obj = cv.asObject(rt);
		code = to_i32(rt, cmd_obj.getProperty(rt, "code"), 0);
		ctx.indent = to_i32(rt, cmd_obj.getProperty(rt, "indent"), 0);
	}

	bool cont = dispatch_command(ctx, code, cc);
	if (cont) {
		ctx.index++;
	}
	flush_branches(ctx);
	interp.setProperty(rt, "_index", jsi::Value(ctx.index));
	interp.setProperty(rt, "_indent", jsi::Value(ctx.indent));
	interp.setProperty(rt, "_waitCount", jsi::Value(ctx.wait_count));
	return cont;
}

// =========================================================================
// JSI bindings (__native.interp*)
// =========================================================================

void GameInterpreter::install_bindings(jsi::Runtime& rt, jsi::Object& native, JsRuntime* self) {
	self->interpreter().props_ = std::make_unique<PropCache>(rt);

	bind_fn(rt, native, "interpReset", 0, [self](jsi::Runtime&, const jsi::Value&, const jsi::Value*, size_t) -> jsi::Value {
		self->interpreter().clear_switches_and_vars();
		return jsi::Value::undefined();
	});

	bind_fn(rt, native, "interpInvalidateActor", 1, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count >= 1) {
			self->interpreter().invalidate_actor(to_i32(rt, args[0], 0));
		}
		return jsi::Value::undefined();
	});

	bind_fn(rt, native, "interpInvalidateAllActors", 0, [self](jsi::Runtime&, const jsi::Value&, const jsi::Value*, size_t) -> jsi::Value {
		self->interpreter().invalidate_all_actors();
		return jsi::Value::undefined();
	});

	bind_fn(rt, native, "interpSetOverrides", 1, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 1 || !args[0].isObject()) return jsi::Value::undefined();
		jsi::Array arr = args[0].asObject(rt).asArray(rt);
		size_t n = arr.size(rt);
		for (size_t i = 0; i < n; ++i) {
			self->interpreter().set_plugin_override(to_i32(rt, arr.getValueAtIndex(rt, i), -1));
		}
		return jsi::Value::undefined();
	});

	bind_fn(rt, native, "interpSetSwitch", 2, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count >= 2) {
			self->interpreter().set_switch(to_i32(rt, args[0]), to_bool(rt, args[1]));
		}
		return jsi::Value::undefined();
	});

	bind_fn(rt, native, "interpSetVar", 2, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count >= 2) {
			int id = to_i32(rt, args[0]);
			if (args[1].isNumber()) {
				self->interpreter().set_variable(id, args[1].getNumber(), true);
			} else {
				self->interpreter().set_variable(id, 0.0, false);
			}
		}
		return jsi::Value::undefined();
	});

	bind_fn(rt, native, "interpSetSelfSwitch", 4, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count >= 4) {
			self->interpreter().set_self_switch(
				to_i32(rt, args[0]),
				to_i32(rt, args[1]),
				to_str(rt, args[2]),
				to_bool(rt, args[3]));
		}
		return jsi::Value::undefined();
	});

	bind_fn(rt, native, "interpCompile", 1, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 1 || !args[0].isObject()) return jsi::Value(0);
		int id = self->interpreter().compile_list(rt, args[0].asObject(rt));
		return jsi::Value(id);
	});

	bind_fn(rt, native, "interpRun", 3, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 1 || !args[0].isObject()) return jsi::Value(0);
		jsi::Object interp = args[0].asObject(rt);
		int list_id = (count >= 2) ? to_i32(rt, args[1], 0) : 0;
		double deadline = (count >= 3) ? to_num(rt, args[2], 0.0) : 0.0;
		int executed = self->interpreter().run(rt, interp, list_id, deadline);
		return jsi::Value(executed);
	});

	bind_fn(rt, native, "interpExecSingle", 2, [self](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 1 || !args[0].isObject()) return jsi::Value(false);
		jsi::Object interp = args[0].asObject(rt);
		int list_id = (count >= 2) ? to_i32(rt, args[1], 0) : 0;
		bool cont = self->interpreter().execute_single(rt, interp, list_id);
		return jsi::Value(cont);
	});
}

} // namespace mv
