#include "hermes/bindings_internal.h"
#include "platform/platform.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <unordered_map>
#include <vector>

namespace mv_jsi {

namespace {

class JsonExWriter {
public:
	JsonExWriter(jsi::Runtime& rt, int fd)
		: rt_(rt),
		  fd_(fd),
		  seen_(rt.global().getPropertyAsFunction(rt, "Map").callAsConstructor(rt).asObject(rt)),
		  prop_constructor_(jsi::PropNameID::forAscii(rt, "constructor")),
		  prop_name_(jsi::PropNameID::forAscii(rt, "name")),
		  prop_toJSON_(jsi::PropNameID::forAscii(rt, "toJSON")),
		  map_get_(seen_.getPropertyAsFunction(rt, "get")),
		  map_set_(seen_.getPropertyAsFunction(rt, "set")) {
		buf_.reserve(kBufCap + 256);
	}

	bool write_root(const jsi::Value& val) {
		if (!emit_value(val, 0)) return false;
		return flush();
	}

private:
	static constexpr size_t kBufCap = 65536;
	static constexpr int kMaxDepth = 100;

	bool flush() {
		if (buf_.empty()) return true;
		if (!platform::write_stream_chunk(fd_, buf_.data(), buf_.size())) {
			ok_ = false;
			return false;
		}
		buf_.clear();
		return true;
	}

	bool put_char(char c) {
		buf_.push_back(c);
		if (buf_.size() >= kBufCap) return flush();
		return true;
	}

	bool put_raw(const char* s, size_t n) {
		if (n == 0) return true;
		if (buf_.size() + n >= kBufCap) {
			if (!flush()) return false;
			if (n >= kBufCap) {
				if (!platform::write_stream_chunk(fd_, s, n)) {
					ok_ = false;
					return false;
				}
				return true;
			}
		}
		buf_.append(s, n);
		return true;
	}

	bool put_lit(const char* s) {
		return put_raw(s, std::strlen(s));
	}

	bool put_i64(int64_t v) {
		char tmp[24];
		char* p = tmp + sizeof(tmp);
		uint64_t u = (v < 0) ? (0ULL - static_cast<uint64_t>(v)) : static_cast<uint64_t>(v);
		do {
			*--p = static_cast<char>('0' + (u % 10));
			u /= 10;
		} while (u > 0);
		if (v < 0) *--p = '-';
		return put_raw(p, static_cast<size_t>((tmp + sizeof(tmp)) - p));
	}

	bool put_num(double d) {
		if (!std::isfinite(d)) return put_lit("null");
		if (d == 0.0) return put_char('0');
		if (d >= -9007199254740992.0 && d <= 9007199254740992.0 && std::trunc(d) == d) {
			return put_i64(static_cast<int64_t>(d));
		}
		char tmp[32];
		int n = std::snprintf(tmp, sizeof(tmp), "%.17g", d);
		if (n <= 0) return put_lit("null");
		return put_raw(tmp, static_cast<size_t>(n));
	}

	bool put_json_str(const std::string& s) {
		static constexpr char kHex[] = "0123456789abcdef";
		if (!put_char('"')) return false;
		const char* p = s.data();
		size_t len = s.size();
		size_t start = 0;
		for (size_t i = 0; i < len; ++i) {
			unsigned char c = static_cast<unsigned char>(p[i]);
			if (c >= 0x20 && c != '"' && c != '\\') continue;
			if (i > start) {
				if (!put_raw(p + start, i - start)) return false;
			}
			switch (c) {
				case '"':  if (!put_raw("\\\"", 2)) return false; break;
				case '\\': if (!put_raw("\\\\", 2)) return false; break;
				case '\b': if (!put_raw("\\b", 2)) return false; break;
				case '\f': if (!put_raw("\\f", 2)) return false; break;
				case '\n': if (!put_raw("\\n", 2)) return false; break;
				case '\r': if (!put_raw("\\r", 2)) return false; break;
				case '\t': if (!put_raw("\\t", 2)) return false; break;
				default: {
					char esc[6] = {'\\', 'u', '0', '0', kHex[(c >> 4) & 0xF], kHex[c & 0xF]};
					if (!put_raw(esc, 6)) return false;
					break;
				}
			}
			start = i + 1;
		}
		if (len > start) {
			if (!put_raw(p + start, len - start)) return false;
		}
		return put_char('"');
	}

	bool is_omitted(const jsi::Value& v) {
		if (v.isUndefined() || v.isSymbol()) return true;
		if (v.isObject() && v.asObject(rt_).isFunction(rt_)) return true;
		return false;
	}

	bool emit_value(const jsi::Value& val, int depth) {
		if (!ok_) return false;
		if (val.isNull() || val.isUndefined() || val.isSymbol()) {
			return put_lit("null");
		}
		if (val.isBool()) {
			return val.getBool() ? put_lit("true") : put_lit("false");
		}
		if (val.isNumber()) {
			return put_num(val.getNumber());
		}
		if (val.isString()) {
			return put_json_str(val.getString(rt_).utf8(rt_));
		}
		if (!val.isObject()) {
			return put_lit("null");
		}
		if (depth >= kMaxDepth) {
			platform::log_error("saveJsonEx: max depth (%d) exceeded", kMaxDepth);
			ok_ = false;
			return false;
		}

		jsi::Object obj = val.asObject(rt_);
		if (obj.isFunction(rt_)) {
			return put_lit("null");
		}

		// Array
		if (obj.isArray(rt_)) {
			jsi::Value prev = map_get_.callWithThis(rt_, seen_, obj);
			if (prev.isNumber()) {
				return put_lit("{\"@r\":") && put_i64(static_cast<int64_t>(prev.getNumber())) && put_char('}');
			}
			int64_t my_id = next_id_++;
			map_set_.callWithThis(rt_, seen_, obj, jsi::Value(static_cast<double>(my_id)));

			jsi::Array arr = obj.asArray(rt_);
			size_t len = arr.size(rt_);
			if (depth > 0) {
				if (!put_lit("{\"@c\":") || !put_i64(my_id) || !put_lit(",\"@a\":[")) return false;
			} else {
				if (!put_char('[')) return false;
			}
			for (size_t i = 0; i < len; ++i) {
				if (i > 0 && !put_char(',')) return false;
				jsi::Value el = arr.getValueAtIndex(rt_, i);
				if (is_omitted(el)) {
					if (!put_lit("null")) return false;
				} else {
					if (!emit_value(el, depth + 1)) return false;
				}
			}
			return depth > 0 ? put_lit("]}") : put_char(']');
		}

		// Check constructor name (Date / RegExp / custom class '@' tag)
		std::string cname;
		jsi::Value ctor = obj.getProperty(rt_, prop_constructor_);
		if (ctor.isObject()) {
			jsi::Value nm = ctor.asObject(rt_).getProperty(rt_, prop_name_);
			if (nm.isString()) {
				cname = nm.asString(rt_).utf8(rt_);
			}
		}
		if (cname == "Date") {
			jsi::Value to_json = obj.getProperty(rt_, prop_toJSON_);
			if (to_json.isObject() && to_json.asObject(rt_).isFunction(rt_)) {
				jsi::Value res = to_json.asObject(rt_).asFunction(rt_).callWithThis(rt_, obj);
				return emit_value(res, depth + 1);
			}
			return put_lit("{}");
		}
		if (cname == "RegExp") {
			return put_lit("{}");
		}

		// Circular reference check via Hermes Map (O(1), zero object mutation)
		jsi::Value prev = map_get_.callWithThis(rt_, seen_, obj);
		if (prev.isNumber()) {
			return put_lit("{\"@r\":") && put_i64(static_cast<int64_t>(prev.getNumber())) && put_char('}');
		}
		int64_t my_id = next_id_++;
		map_set_.callWithThis(rt_, seen_, obj, jsi::Value(static_cast<double>(my_id)));

		if (!put_lit("{\"@c\":") || !put_i64(my_id)) return false;
		if (!cname.empty() && cname != "Object") {
			if (!put_lit(",\"@\":") || !put_json_str(cname)) return false;
		}

		jsi::Array names = obj.getPropertyNames(rt_);
		size_t nkeys = names.size(rt_);
		for (size_t i = 0; i < nkeys; ++i) {
			jsi::String key_js = names.getValueAtIndex(rt_, i).asString(rt_);
			std::string key = key_js.utf8(rt_);
			if (key.size() >= 2 && key[0] == '@') continue;
			jsi::Value kv = obj.getProperty(rt_, key_js);
			if (is_omitted(kv)) continue;
			if (!put_char(',') || !put_json_str(key) || !put_char(':')) return false;
			if (!emit_value(kv, depth + 1)) return false;
		}
		return put_char('}');
	}

	jsi::Runtime& rt_;
	int fd_;
	bool ok_ = true;
	int64_t next_id_ = 1;
	std::string buf_;
	jsi::Object seen_;
	jsi::PropNameID prop_constructor_;
	jsi::PropNameID prop_name_;
	jsi::PropNameID prop_toJSON_;
	jsi::Function map_get_;
	jsi::Function map_set_;
};

class JsonExReader {
public:
	JsonExReader(jsi::Runtime& rt, const char* data, size_t len)
		: rt_(rt),
		  p_(data),
		  end_(data + len),
		  global_(rt.global()),
		  obj_create_(global_.getPropertyAsObject(rt, "Object").getPropertyAsFunction(rt, "create")),
		  obj_set_proto_(global_.getPropertyAsObject(rt, "Object").getPropertyAsFunction(rt, "setPrototypeOf")),
		  prop_prototype_(jsi::PropNameID::forAscii(rt, "prototype")) {
		prop_cache_.reserve(256);
		proto_cache_.reserve(64);
		registry_.reserve(16384);
	}

	std::optional<jsi::Value> parse_root() {
		skip_ws();
		if (p_ >= end_ || (*p_ != '{' && *p_ != '[')) return std::nullopt;
		int64_t pending_ref = 0;
		auto root = parse_value(0, &pending_ref);
		if (!ok_) return std::nullopt;
		// Resolve any rare forward '@r' circular references
		for (const auto& pr : pending_refs_) {
			const jsi::Value* target = lookup_reg(pr.ref_id);
			if (!target) continue;
			jsi::Object parent = pr.parent.asObject(rt_);
			if (pr.is_array) {
				parent.asArray(rt_).setValueAtIndex(rt_, pr.index, jsi::Value(rt_, *target));
			} else {
				parent.setProperty(rt_, intern_prop(pr.key), jsi::Value(rt_, *target));
			}
		}
		return root;
	}

private:
	static constexpr int kMaxDepth = 100;
	static constexpr size_t kFlatRegCap = 262144;

	void register_id(int64_t id, jsi::Value val) {
		if (id <= 0) return;
		size_t idx = static_cast<size_t>(id);
		if (idx < kFlatRegCap) {
			if (idx >= registry_.size()) {
				registry_.resize(idx + 1);
			}
			registry_[idx].emplace(std::move(val));
		} else {
			extra_registry_.emplace(id, std::move(val));
		}
	}

	const jsi::Value* lookup_reg(int64_t id) const {
		if (id <= 0) return nullptr;
		size_t idx = static_cast<size_t>(id);
		if (idx < registry_.size() && registry_[idx].has_value()) {
			return &(*registry_[idx]);
		}
		auto it = extra_registry_.find(id);
		return (it != extra_registry_.end()) ? &it->second : nullptr;
	}

	struct PendingRef {
		jsi::Value parent;
		std::string key;
		size_t index = 0;
		bool is_array = false;
		int64_t ref_id = 0;
	};

	void skip_ws() {
		while (p_ < end_) {
			unsigned char c = static_cast<unsigned char>(*p_);
			if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
				++p_;
			} else {
				break;
			}
		}
	}

	const jsi::PropNameID& intern_prop(const std::string& key) {
		auto it = prop_cache_.find(key);
		if (it != prop_cache_.end()) return it->second;
		auto res = prop_cache_.emplace(key, jsi::PropNameID::forUtf8(rt_, key));
		return res.first->second;
	}

	const jsi::Value* get_prototype(const std::string& cname) {
		auto it = proto_cache_.find(cname);
		if (it != proto_cache_.end()) {
			return it->second.isObject() ? &it->second : nullptr;
		}
		jsi::Value ctor = global_.getProperty(rt_, cname.c_str());
		jsi::Value proto = jsi::Value::undefined();
		if (ctor.isObject()) {
			jsi::Value p = ctor.asObject(rt_).getProperty(rt_, prop_prototype_);
			if (p.isObject()) proto = std::move(p);
		}
		auto res = proto_cache_.emplace(cname, std::move(proto));
		return res.first->second.isObject() ? &res.first->second : nullptr;
	}

	static int hex_val(char c) {
		if (c >= '0' && c <= '9') return c - '0';
		if (c >= 'a' && c <= 'f') return c - 'a' + 10;
		if (c >= 'A' && c <= 'F') return c - 'A' + 10;
		return -1;
	}

	bool parse_hex4(uint32_t& out) {
		if (p_ + 4 > end_) { ok_ = false; return false; }
		uint32_t v = 0;
		for (int i = 0; i < 4; ++i) {
			int d = hex_val(p_[i]);
			if (d < 0) { ok_ = false; return false; }
			v = (v << 4) | static_cast<uint32_t>(d);
		}
		p_ += 4;
		out = v;
		return true;
	}

	static void append_utf8(std::string& out, uint32_t cp) {
		if (cp <= 0x7F) {
			out.push_back(static_cast<char>(cp));
		} else if (cp <= 0x7FF) {
			out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
			out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
		} else if (cp <= 0xFFFF) {
			out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
			out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
		} else {
			out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
			out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
		}
	}

	// Fast string parser: sets out_ptr/out_len for clean strings (zero allocation),
	// or populates scratch and points to it for escaped strings.
	bool parse_raw_string(const char*& out_ptr, size_t& out_len, std::string& scratch) {
		if (p_ >= end_ || *p_ != '"') { ok_ = false; return false; }
		++p_;
		const char* start = p_;
		while (p_ < end_) {
			char c = *p_;
			if (c == '"') {
				out_ptr = start;
				out_len = static_cast<size_t>(p_ - start);
				++p_;
				return true;
			}
			if (c == '\\') break;
			++p_;
		}
		if (p_ >= end_) { ok_ = false; return false; }

		// Slow path: string contains escape sequences
		scratch.assign(start, static_cast<size_t>(p_ - start));
		while (p_ < end_) {
			char c = *p_++;
			if (c == '"') {
				out_ptr = scratch.data();
				out_len = scratch.size();
				return true;
			}
			if (c == '\\') {
				if (p_ >= end_) { ok_ = false; return false; }
				char esc = *p_++;
				switch (esc) {
					case '"':  scratch.push_back('"'); break;
					case '\\': scratch.push_back('\\'); break;
					case '/':  scratch.push_back('/'); break;
					case 'b':  scratch.push_back('\b'); break;
					case 'f':  scratch.push_back('\f'); break;
					case 'n':  scratch.push_back('\n'); break;
					case 'r':  scratch.push_back('\r'); break;
					case 't':  scratch.push_back('\t'); break;
					case 'u': {
						uint32_t cp = 0;
						if (!parse_hex4(cp)) return false;
						if (cp >= 0xD800 && cp <= 0xDBFF && p_ + 2 <= end_ && p_[0] == '\\' && p_[1] == 'u') {
							p_ += 2;
							uint32_t low = 0;
							if (!parse_hex4(low)) return false;
							if (low >= 0xDC00 && low <= 0xDFFF) {
								cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
							}
						}
						append_utf8(scratch, cp);
						break;
					}
					default:
						scratch.push_back(esc);
						break;
				}
			} else {
				scratch.push_back(c);
			}
		}
		ok_ = false;
		return false;
	}

	double parse_number() {
		const char* start = p_;
		bool neg = false;
		if (p_ < end_ && *p_ == '-') { neg = true; ++p_; }
		uint64_t iv = 0;
		int digits = 0;
		while (p_ < end_ && *p_ >= '0' && *p_ <= '9') {
			if (digits < 15) iv = iv * 10 + static_cast<uint64_t>(*p_ - '0');
			++digits;
			++p_;
		}
		if (digits == 0) { ok_ = false; return 0.0; }
		if (digits <= 15 && (p_ >= end_ || (*p_ != '.' && *p_ != 'e' && *p_ != 'E'))) {
			double d = static_cast<double>(iv);
			return neg ? -d : d;
		}
		// Fallback to strtod for floats / exponents / huge integers
		while (p_ < end_) {
			char c = *p_;
			if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') {
				++p_;
			} else {
				break;
			}
		}
		std::string num_str(start, static_cast<size_t>(p_ - start));
		char* ep = nullptr;
		double d = std::strtod(num_str.c_str(), &ep);
		if (ep == num_str.c_str()) { ok_ = false; return 0.0; }
		return d;
	}

	jsi::Value parse_array(int depth, int64_t reg_id) {
		++p_; // skip '['
		skip_ws();
		std::vector<jsi::Value> elems;
		std::vector<std::pair<size_t, int64_t>> local_refs;
		if (p_ < end_ && *p_ == ']') {
			++p_;
		} else {
			while (p_ < end_ && ok_) {
				int64_t child_ref = 0;
				jsi::Value el = parse_value(depth + 1, &child_ref);
				if (!ok_) return jsi::Value::undefined();
				if (child_ref > 0) {
					local_refs.emplace_back(elems.size(), child_ref);
				}
				elems.push_back(std::move(el));
				skip_ws();
				if (p_ < end_ && *p_ == ',') {
					++p_;
					skip_ws();
				} else if (p_ < end_ && *p_ == ']') {
					++p_;
					break;
				} else {
					ok_ = false;
					return jsi::Value::undefined();
				}
			}
		}
		jsi::Array arr(rt_, elems.size());
		for (size_t i = 0; i < elems.size(); ++i) {
			arr.setValueAtIndex(rt_, i, std::move(elems[i]));
		}
		if (reg_id > 0) {
			register_id(reg_id, jsi::Value(rt_, arr));
		}
		for (const auto& lr : local_refs) {
			const jsi::Value* target = lookup_reg(lr.second);
			if (target) {
				arr.setValueAtIndex(rt_, lr.first, jsi::Value(rt_, *target));
			} else {
				pending_refs_.push_back(PendingRef{jsi::Value(rt_, arr), {}, lr.first, true, lr.second});
			}
		}
		return jsi::Value(rt_, arr);
	}

	jsi::Value parse_object(int depth, int64_t* out_pending_ref) {
		++p_; // skip '{'
		skip_ws();
		if (p_ < end_ && *p_ == '}') {
			++p_;
			return jsi::Value(rt_, jsi::Object(rt_));
		}

		int64_t cid = 0;
		std::string cname;
		bool has_cname = false;
		std::optional<jsi::Object> obj;
		bool registered = false;
		bool proto_applied = false;
		std::string key_scratch;
		std::string val_scratch;

		auto ensure_obj = [&]() {
			if (obj.has_value()) return;
			if (has_cname) {
				const jsi::Value* proto = get_prototype(cname);
				if (proto) {
					obj = obj_create_.call(rt_, *proto).asObject(rt_);
					proto_applied = true;
				} else {
					obj = jsi::Object(rt_);
				}
			} else {
				obj = jsi::Object(rt_);
			}
			if (cid > 0 && !registered) {
				register_id(cid, jsi::Value(rt_, *obj));
				registered = true;
			}
		};

		while (p_ < end_ && ok_) {
			const char* kptr = nullptr;
			size_t klen = 0;
			if (!parse_raw_string(kptr, klen, key_scratch)) return jsi::Value::undefined();
			skip_ws();
			if (p_ >= end_ || *p_ != ':') { ok_ = false; return jsi::Value::undefined(); }
			++p_;
			skip_ws();

			// Handle JsonEx metadata keys ('@c', '@', '@a', '@r') directly without allocating JS properties
			if (klen == 2 && kptr[0] == '@' && kptr[1] == 'c') {
				cid = static_cast<int64_t>(parse_number());
				if (obj.has_value() && cid > 0 && !registered) {
					register_id(cid, jsi::Value(rt_, *obj));
					registered = true;
				}
			} else if (klen == 1 && kptr[0] == '@') {
				const char* vptr = nullptr;
				size_t vlen = 0;
				if (!parse_raw_string(vptr, vlen, val_scratch)) return jsi::Value::undefined();
				cname.assign(vptr, vlen);
				has_cname = !cname.empty() && cname != "Object";
				if (obj.has_value() && has_cname && !proto_applied) {
					const jsi::Value* proto = get_prototype(cname);
					if (proto) {
						obj_set_proto_.call(rt_, *obj, *proto);
						proto_applied = true;
					}
				}
			} else if (klen == 2 && kptr[0] == '@' && kptr[1] == 'r') {
				int64_t ref_id = static_cast<int64_t>(parse_number());
				skip_ws();
				if (p_ < end_ && *p_ == '}') {
					++p_;
				} else {
					ok_ = false;
					return jsi::Value::undefined();
				}
				const jsi::Value* target = lookup_reg(ref_id);
				if (target) {
					return jsi::Value(rt_, *target);
				}
				if (out_pending_ref) *out_pending_ref = ref_id;
				return jsi::Value::undefined();
			} else if (klen == 2 && kptr[0] == '@' && kptr[1] == 'a') {
				if (p_ >= end_ || *p_ != '[') { ok_ = false; return jsi::Value::undefined(); }
				jsi::Value arr = parse_array(depth, cid);
				if (!ok_) return jsi::Value::undefined();
				skip_ws();
				// Allow trailing '@c' if an older save wrote '@a' before '@c'
				while (p_ < end_ && *p_ == ',') {
					++p_;
					skip_ws();
					const char* tkp = nullptr;
					size_t tkl = 0;
					if (!parse_raw_string(tkp, tkl, key_scratch)) return jsi::Value::undefined();
					skip_ws();
					if (p_ >= end_ || *p_ != ':') { ok_ = false; return jsi::Value::undefined(); }
					++p_;
					skip_ws();
					if (tkl == 2 && tkp[0] == '@' && tkp[1] == 'c') {
						cid = static_cast<int64_t>(parse_number());
						if (cid > 0) register_id(cid, jsi::Value(rt_, arr));
					} else {
						parse_value(depth + 1, nullptr);
					}
					skip_ws();
				}
				if (p_ < end_ && *p_ == '}') {
					++p_;
					return arr;
				}
				ok_ = false;
				return jsi::Value::undefined();
			} else {
				std::string key(kptr, klen);
				ensure_obj();
				int64_t child_ref = 0;
				jsi::Value kv = parse_value(depth + 1, &child_ref);
				if (!ok_) return jsi::Value::undefined();
				if (child_ref > 0) {
					pending_refs_.push_back(PendingRef{jsi::Value(rt_, *obj), std::move(key), 0, false, child_ref});
				} else {
					obj->setProperty(rt_, intern_prop(key), std::move(kv));
				}
			}

			skip_ws();
			if (p_ < end_ && *p_ == ',') {
				++p_;
				skip_ws();
			} else if (p_ < end_ && *p_ == '}') {
				++p_;
				break;
			} else {
				ok_ = false;
				return jsi::Value::undefined();
			}
		}

		ensure_obj();
		return jsi::Value(rt_, *obj);
	}

	jsi::Value parse_value(int depth, int64_t* out_pending_ref) {
		if (!ok_ || depth >= kMaxDepth) { ok_ = false; return jsi::Value::undefined(); }
		skip_ws();
		if (p_ >= end_) { ok_ = false; return jsi::Value::undefined(); }
		char c = *p_;
		if (c == '{') return parse_object(depth, out_pending_ref);
		if (c == '[') return parse_array(depth, 0);
		if (c == '"') {
			const char* sptr = nullptr;
			size_t slen = 0;
			std::string scratch;
			if (!parse_raw_string(sptr, slen, scratch)) return jsi::Value::undefined();
			return jsi::Value(rt_, jsi::String::createFromUtf8(
				rt_, reinterpret_cast<const uint8_t*>(sptr), slen));
		}
		if (c == 't' && p_ + 4 <= end_ && std::memcmp(p_, "true", 4) == 0) {
			p_ += 4;
			return jsi::Value(true);
		}
		if (c == 'f' && p_ + 5 <= end_ && std::memcmp(p_, "false", 5) == 0) {
			p_ += 5;
			return jsi::Value(false);
		}
		if (c == 'n' && p_ + 4 <= end_ && std::memcmp(p_, "null", 4) == 0) {
			p_ += 4;
			return jsi::Value::null();
		}
		if (c == '-' || (c >= '0' && c <= '9')) {
			return jsi::Value(parse_number());
		}
		ok_ = false;
		return jsi::Value::undefined();
	}

	jsi::Runtime& rt_;
	const char* p_;
	const char* end_;
	bool ok_ = true;
	jsi::Object global_;
	jsi::Function obj_create_;
	jsi::Function obj_set_proto_;
	jsi::PropNameID prop_prototype_;
	std::unordered_map<std::string, jsi::PropNameID> prop_cache_;
	std::unordered_map<std::string, jsi::Value> proto_cache_;
	std::vector<std::optional<jsi::Value>> registry_;
	std::unordered_map<int64_t, jsi::Value> extra_registry_;
	std::vector<PendingRef> pending_refs_;
};

} // namespace

void install_json_bindings(jsi::Runtime& rt, jsi::Object& native) {
	bind_fn(rt, native, "saveJsonEx", 2, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 2) return jsi::Value(false);
		std::string path = platform::resolve_game_path(to_str(rt, args[1]));
		std::string tmp_path = path + ".tmp";
		int fd = platform::open_write_stream(tmp_path);
		if (fd < 0) return jsi::Value(false);
		JsonExWriter writer(rt, fd);
		bool ok = writer.write_root(args[0]);
		bool closed = platform::close_write_stream(fd);
		if (!ok || !closed) {
			platform::delete_file(tmp_path);
			return jsi::Value(false);
		}
		if (!platform::rename_file(tmp_path, path)) {
			platform::delete_file(tmp_path);
			return jsi::Value(false);
		}
		return jsi::Value(true);
	});

	bind_fn(rt, native, "loadJsonEx", 1, [](jsi::Runtime& rt, const jsi::Value&, const jsi::Value* args, size_t count) -> jsi::Value {
		if (count < 1) return jsi::Value::undefined();
		std::string path = platform::resolve_game_path(to_str(rt, args[0]));
		std::vector<uint8_t> bytes;
		if (!platform::read_file_bytes(path, bytes) || bytes.empty()) {
			return jsi::Value::undefined();
		}
		// Only parse plain UTF-8 JSON natively; legacy LZString saves return undefined so JS falls back cleanly.
		JsonExReader reader(rt, reinterpret_cast<const char*>(bytes.data()), bytes.size());
		auto res = reader.parse_root();
		if (!res.has_value()) return jsi::Value::undefined();
		return std::move(*res);
	});
}

} // namespace mv_jsi
