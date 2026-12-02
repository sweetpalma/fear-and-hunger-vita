#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace facebook {
namespace jsi {
class Runtime;
class Object;
class Value;
}
}

class JsRuntime;

namespace mv {

// Compiled flat representation of an RPG Maker MV event command list.
// Precomputes O(1) branch-skip, loop-repeat, loop-break, and label-jump targets
// plus unpacked integer parameters for hot control-flow & state commands.
struct CompiledCmd {
	int16_t code = 0;
	int16_t indent = 0;
	int32_t skip_to = 0;  // last index with indent > this.indent (for skipBranch)
	int32_t jump_to = -1; // 413->112, 113->413, 119->118
	int32_t p0 = 0;
	int32_t p1 = 0;
	int32_t p2 = 0;
	int32_t p3 = 0;
	int32_t p4 = 0;
	uint8_t flags = 0;
	std::string s0;       // self-switch key ("A".."D") or label name
};

enum CompiledFlags : uint8_t {
	CMD_FLAG_NONE = 0,
	CMD_FLAG_P3_NON_INT = 1 << 0, // 111 var compare with float/string constant
	CMD_FLAG_P4_NON_INT = 1 << 1, // 122 set constant with float/string
};

struct CompiledList {
	int id = 0;
	std::vector<CompiledCmd> cmds;
};

// Native RPG Maker MV Game_Interpreter covering all 112 event commands (101..603).
// Hot control-flow and switch/variable/self-switch commands run purely in C++
// against mirrored state; all remaining commands execute natively via JSI while
// automatically delegating any plugin-overridden commandNNN back to JS.
class GameInterpreter {
public:
	GameInterpreter();
	~GameInterpreter();

	// Reset cached state (called on new game / save load / shutdown).
	void reset_state();
	// Release JSI PropNameID cache (must be called BEFORE HermesRuntime is destroyed).
	void shutdown_jsi();

	// Mark a command code as overridden by a JS plugin (delegated to JS).
	void set_plugin_override(int code);
	bool is_plugin_overridden(int code) const;

	// State mirror synchronization (called from JS shims on state mutation).
	void set_switch(int id, bool val);
	void set_variable(int id, double val, bool is_num);
	void set_self_switch(int map_id, int event_id, const std::string& ch, bool val);
	void invalidate_actor(int actor_id);
	void invalidate_all_actors();
	void clear_switches_and_vars();

	// Compile a JS event command list into a CompiledList and return its ID.
	int compile_list(facebook::jsi::Runtime& rt, const facebook::jsi::Object& list_arr);
	void clear_compiled_lists();

	// Execute a Game_Interpreter's update loop natively until wait, terminate,
	// scene change, freeze limit, or optional deadline_ms (> 0).
	// Returns the number of commands executed.
	int run(facebook::jsi::Runtime& rt,
			facebook::jsi::Object& interp,
			int list_id,
			double deadline_ms = 0.0);

	// Execute a single command at interp._index (used by executeCommand fallback).
	// Returns true if execution should continue, false if blocked/waiting.
	bool execute_single(facebook::jsi::Runtime& rt,
						facebook::jsi::Object& interp,
						int list_id);

	// Install __native.interp* JSI bindings.
	static void install_bindings(facebook::jsi::Runtime& rt,
								 facebook::jsi::Object& native,
								 JsRuntime* self);

private:
	// Per-run execution context (stack-allocated during run/execute_single).
	struct ExecCtx {
		facebook::jsi::Runtime& rt;
		facebook::jsi::Object& interp;
		facebook::jsi::Object& list_arr;
		const CompiledList* compiled; // may be null for tiny uncompiled lists
		int list_len = 0;
		int index = 0;
		int indent = 0;
		int map_id = 0;
		int event_id = 0;
		int wait_count = 0;
		bool wait_mode_set = false;
		bool dirty_index = false;
		bool check_scene_change = false;
		// Inline branch cache for indents 0..31 (0=uncached, 1=false, 2=true, 3=null)
		uint8_t branch_state[32] = {};
		uint8_t branch_dirty[32] = {};
		bool any_branch_dirty = false;
	};

	void flush_branches(ExecCtx& ctx);

	bool dispatch_command(ExecCtx& ctx, int code, const CompiledCmd* cc);

	// Fast-path helpers (0 JSI calls when mirrored)
	struct ActorMirror {
		bool known = false;
		bool exists = false;
		bool in_party = false;
		int class_id = 0;
		std::string name;
		std::vector<int> skills;
		std::vector<int> weapons;
		std::vector<int> armors;
		std::vector<int> states;
	};
	const ActorMirror& get_actor_mirror(facebook::jsi::Runtime& rt, int actor_id);

	bool get_switch(facebook::jsi::Runtime& rt, int id);
	double get_variable_num(facebook::jsi::Runtime& rt, int id, bool& is_num);
	bool get_self_switch(facebook::jsi::Runtime& rt, int map_id, int event_id, const std::string& ch);
	void write_switch(facebook::jsi::Runtime& rt, int id, bool val);
	void write_variable(facebook::jsi::Runtime& rt, int id, const facebook::jsi::Value& val);
	void write_self_switch(facebook::jsi::Runtime& rt, int map_id, int event_id, const std::string& ch, bool val);

	void skip_branch(ExecCtx& ctx, const CompiledCmd* cc);
	void jump_to(ExecCtx& ctx, int target_index);
	int next_event_code(ExecCtx& ctx);
	facebook::jsi::Object current_params(ExecCtx& ctx);
	facebook::jsi::Object params_at(ExecCtx& ctx, int idx);

	// Helper equivalents of Game_Interpreter prototype methods
	facebook::jsi::Value get_character(ExecCtx& ctx, int param);
	double operate_value(ExecCtx& ctx, int operation, int operand_type, int operand);
	double game_data_operand(ExecCtx& ctx, int type, int p1, int p2);
	void operate_variable(ExecCtx& ctx, int var_id, int op_type, const facebook::jsi::Value& val);
	void change_hp(ExecCtx& ctx, facebook::jsi::Object& target, double value, bool allow_death);
	std::vector<facebook::jsi::Object> collect_actors_ex(ExecCtx& ctx, int p1, int p2);
	std::vector<facebook::jsi::Object> collect_enemies(ExecCtx& ctx, int idx);
	std::vector<facebook::jsi::Object> collect_battlers(ExecCtx& ctx, int p1, int p2);
	void setup_choices(ExecCtx& ctx, const facebook::jsi::Object& params);
	void setup_num_input(ExecCtx& ctx, const facebook::jsi::Object& params);
	void setup_item_choice(ExecCtx& ctx, const facebook::jsi::Object& params);
	void set_wait_mode(ExecCtx& ctx, const char* mode);
	void set_branch(ExecCtx& ctx, int indent, const facebook::jsi::Value& val);
	facebook::jsi::Value get_branch(ExecCtx& ctx, int indent);

	// Delegate a single command to JS (for plugin-overridden commandNNN)
	bool delegate_to_js(ExecCtx& ctx, int code);

	// State mirrors
	std::vector<uint8_t> switches_;        // 0 = false, 1 = true
	std::vector<uint8_t> switch_known_;    // 1 = synced with JS
	std::vector<double> vars_num_;
	std::vector<uint8_t> vars_state_;      // 0 = unknown, 1 = numeric, 2 = non-numeric (read JS)
	std::unordered_map<uint64_t, bool> self_switches_;
	std::vector<ActorMirror> actors_;

	// Cached JSI PropNameIDs (destroyed in shutdown_jsi() before HermesRuntime dies)
	struct PropCache;
	std::unique_ptr<PropCache> props_;

	// Plugin-overridden command codes (0..700)
	uint8_t plugin_overridden_[704] = {};

	// Compiled command list cache
	int next_list_id_ = 1;
	std::unordered_map<int, CompiledList> compiled_lists_;
};

} // namespace mv
