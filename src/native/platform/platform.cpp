#include "platform/platform.h"
#include "platform/lz4_block.h"

#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <sys/stat.h>

#ifdef PLATFORM_VITA
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/power.h>
#endif

namespace platform {

static std::string g_game_dir;
static std::string g_save_dir;
static std::string g_shim_path;

// --- Single-file MVPAK001 virtual archive ---
struct PakEntry {
	uint64_t offset;
	uint64_t size;
};

static FILE* g_pak_file = nullptr;
static std::string g_pak_path;
#ifdef PLATFORM_VITA
// Atomic because readers load it without holding g_pak_mu (see read_file_bytes).
static std::atomic<SceUID> g_pak_fd{-1};
#endif
static bool g_pak_mounted = false;
// Set when a game.pak was found on disk but mount_pak() rejected it. Keeps
// "no archive installed" distinguishable from "the archive is damaged", which
// need different advice: copy the file vs. re-copy or re-bundle it.
static bool g_pak_found_but_invalid = false;
static FILE* g_log_file = nullptr;
// Guards only the stdio read path (g_pak_file), which mutates a shared file
// position. The Vita sceIoPread path is positional and needs no serialization.
static std::mutex g_pak_mu;
static std::unordered_map<std::string, PakEntry> g_pak_index;

static bool mount_pak(const std::string& pak_path) {
	double t0 = now_ms();
	char hdr[24] = {};
	uint32_t count = 0;
	uint32_t reserved = 0;
	uint64_t toc_offset = 0;
	uint64_t file_size = 0;
	std::vector<uint8_t> toc_buf;
	double t_read0 = 0.0, t_read1 = 0.0;

#ifdef PLATFORM_VITA
	// Use direct sceIoOpen/sceIoPread from the start (bypasses newlib's 1 KB stdio buffer)
	SceUID fd = sceIoOpen(pak_path.c_str(), SCE_O_RDONLY, 0);
	if (fd < 0) return false;

	if (sceIoPread(fd, hdr, 24, 0) != 24 || std::memcmp(hdr, "MVPAK001", 8) != 0) {
		sceIoClose(fd);
		log_error("Invalid MVPAK header in %s", pak_path.c_str());
		return false;
	}
	std::memcpy(&count, hdr + 8, 4);
	std::memcpy(&reserved, hdr + 12, 4);
	std::memcpy(&toc_offset, hdr + 16, 8);
	(void)reserved;

	SceOff end_off = sceIoLseek(fd, 0, SCE_SEEK_END);
	if (end_off < 0 || static_cast<uint64_t>(end_off) < toc_offset) {
		sceIoClose(fd);
		return false;
	}
	file_size = static_cast<uint64_t>(end_off);
	size_t toc_bytes = static_cast<size_t>(file_size - toc_offset);

	t_read0 = now_ms();
	toc_buf.resize(toc_bytes);
	if (toc_bytes > 0 && sceIoPread(fd, toc_buf.data(), static_cast<SceSize>(toc_bytes), static_cast<SceOff>(toc_offset)) != static_cast<int>(toc_bytes)) {
		sceIoClose(fd);
		return false;
	}
	t_read1 = now_ms();
#else
	FILE* f = std::fopen(pak_path.c_str(), "rb");
	if (!f) return false;

	if (std::fread(hdr, 1, 24, f) != 24 || std::memcmp(hdr, "MVPAK001", 8) != 0) {
		std::fclose(f);
		log_error("Invalid MVPAK header in %s", pak_path.c_str());
		return false;
	}
	std::memcpy(&count, hdr + 8, 4);
	std::memcpy(&reserved, hdr + 12, 4);
	std::memcpy(&toc_offset, hdr + 16, 8);
	(void)reserved;

	if (fseeko(f, 0, SEEK_END) != 0) {
		std::fclose(f);
		return false;
	}
	off_t file_end = ftello(f);
	if (file_end < 0 || static_cast<uint64_t>(file_end) < toc_offset) {
		std::fclose(f);
		return false;
	}
	file_size = static_cast<uint64_t>(file_end);
	size_t toc_bytes = static_cast<size_t>(file_size - toc_offset);
	if (fseeko(f, static_cast<off_t>(toc_offset), SEEK_SET) != 0) {
		std::fclose(f);
		return false;
	}

	t_read0 = now_ms();
	toc_buf.resize(toc_bytes);
	if (toc_bytes > 0 && std::fread(toc_buf.data(), 1, toc_bytes, f) != toc_bytes) {
		std::fclose(f);
		return false;
	}
	t_read1 = now_ms();
#endif

	g_pak_index.clear();
	g_pak_index.reserve(count);
	size_t pos = 0;
	uint32_t mvtex_count = 0;
	for (uint32_t i = 0; i < count; ++i) {
		if (pos + 2 > toc_bytes) {
#ifdef PLATFORM_VITA
			sceIoClose(fd);
#else
			std::fclose(f);
#endif
			return false;
		}
		uint16_t plen = 0;
		std::memcpy(&plen, toc_buf.data() + pos, 2);
		pos += 2;
		if (pos + plen + 16 > toc_bytes) {
#ifdef PLATFORM_VITA
			sceIoClose(fd);
#else
			std::fclose(f);
#endif
			return false;
		}
		std::string rel(reinterpret_cast<const char*>(toc_buf.data() + pos), plen);
		pos += plen;
		PakEntry e{};
		std::memcpy(&e.offset, toc_buf.data() + pos, 8);
		std::memcpy(&e.size, toc_buf.data() + pos + 8, 8);
		pos += 16;
		if (rel.size() > 6 && rel.compare(rel.size() - 6, 6, ".mvtex") == 0) {
			mvtex_count++;
		}
		g_pak_index.emplace(std::move(rel), e);
	}
	double t_idx1 = now_ms();

#ifdef PLATFORM_VITA
	g_pak_fd.store(fd, std::memory_order_release);
#else
	g_pak_file = f;
#endif
	g_pak_path = pak_path;
	g_pak_mounted = true;
	double t_end = now_ms();
	log_info("Mounted %s (%u files indexed, %u .mvtex) [BootProf: total=%.1fms toc_read=%.1fms(%uKB) toc_index=%.1fms]",
			 pak_path.c_str(), count, mvtex_count,
			 t_end - t0, t_read1 - t_read0, static_cast<unsigned>(toc_bytes / 1024), t_idx1 - t_read1);
	return true;
}

static std::string to_pak_key(const std::string& full_path) {
	if (full_path.size() > g_game_dir.size() + 1 &&
		full_path.compare(0, g_game_dir.size(), g_game_dir) == 0 &&
		full_path[g_game_dir.size()] == '/') {
		return full_path.substr(g_game_dir.size() + 1);
	}
	return {};
}

void shutdown() {
	std::lock_guard<std::mutex> lock(g_pak_mu);
#ifdef PLATFORM_VITA
	// Callers are expected to have stopped every reader first (main.cpp shuts down
	// the JsRuntime, which joins the ImageLoader workers, before platform::shutdown).
	// Clearing the fd before closing it means a straggling lock-free reader sees -1
	// and fails gracefully instead of preading a closed descriptor.
	SceUID fd = g_pak_fd.exchange(-1, std::memory_order_acq_rel);
	if (fd >= 0) {
		sceIoClose(fd);
	}
#endif
	if (g_pak_file) {
		std::fclose(g_pak_file);
		g_pak_file = nullptr;
	}
	g_pak_mounted = false;
	g_pak_path.clear();
	g_pak_index.clear();
	if (g_log_file) {
		std::fclose(g_log_file);
		g_log_file = nullptr;
	}
}

static std::string url_decode(const std::string& in) {
	std::string out;
	out.reserve(in.size());
	for (size_t i = 0; i < in.size(); ++i) {
		if (in[i] == '%' && i + 2 < in.size()) {
			char hex[3] = {in[i + 1], in[i + 2], 0};
			char* end = nullptr;
			long val = std::strtol(hex, &end, 16);
			if (end == hex + 2) {
				out.push_back(static_cast<char>(val));
				i += 2;
				continue;
			}
		}
		out.push_back(in[i]);
	}
	return out;
}

void ensure_dir(const std::string& dir_path) {
	if (dir_path.empty()) return;
	std::string cur;
	for (size_t i = 0; i < dir_path.size(); ++i) {
		cur.push_back(dir_path[i]);
		if (dir_path[i] == '/' && cur.size() > 1) {
#ifdef PLATFORM_VITA
			sceIoMkdir(cur.c_str(), 0777);
#else
			mkdir(cur.c_str(), 0755);
#endif
		}
	}
#ifdef PLATFORM_VITA
	sceIoMkdir(dir_path.c_str(), 0777);
#else
	mkdir(dir_path.c_str(), 0755);
#endif
}

void init(const std::string& game_dir_override, const std::string& pak_override) {
#ifdef PLATFORM_VITA
	// Boost Vita clocks to max (444MHz CPU / 222MHz GPU) for RPG Maker MV JS performance
	scePowerSetArmClockFrequency(444);
	scePowerSetBusClockFrequency(222);
	scePowerSetGpuClockFrequency(222);
	scePowerSetGpuXbarClockFrequency(166);

	g_game_dir = game_dir_override.empty() ? "ux0:data/funger/www" : game_dir_override;
	g_save_dir = "ux0:data/funger/save";
	g_shim_path = "app0:bootstrap.js";
	ensure_dir("ux0:data/funger");
	g_log_file = std::fopen("ux0:data/funger/debug.log", "w");
#else
	g_game_dir = game_dir_override.empty() ? "build/game_data" : game_dir_override;
	g_save_dir = g_game_dir + "/save";
	g_shim_path = "src/shim/bootstrap.js";
#endif
	ensure_dir(g_save_dir);

	// Auto-mount single-file game.pak if present (fast transfer & I/O on PS Vita).
	// A candidate that exists on disk but fails to mount is recorded before
	// moving on: the fallback to the next candidate is preserved (a damaged
	// ux0: copy must still lose to a good app0: one), but if nothing mounts at
	// all, the note is what keeps a damaged archive from being reported as a
	// missing one.
#ifdef PLATFORM_VITA
	const std::vector<std::string> candidates =
		!pak_override.empty() ? std::vector<std::string>{pak_override}
							  : std::vector<std::string>{"ux0:data/funger/game.pak", "app0:game.pak"};
#else
	const std::vector<std::string> candidates =
		!pak_override.empty() ? std::vector<std::string>{pak_override}
							  : std::vector<std::string>{g_game_dir + "/game.pak", "build/game.pak"};
#endif
	for (const std::string& c : candidates) {
		if (mount_pak(c)) break;
		struct stat st {};
		if (stat(c.c_str(), &st) == 0) {
			g_pak_found_but_invalid = true;
			log_error("game.pak at %s exists but could not be mounted", c.c_str());
		}
	}
}

bool pak_mounted() { return g_pak_mounted; }

static std::string g_game_data_detail;

const std::string& game_data_detail() { return g_game_data_detail; }

GameDataStatus game_data_status() {
	g_game_data_detail.clear();

	const std::string system_json = resolve_game_path("data/System.json");

	if (!file_exists(system_json)) {
		// Nothing to read. Which message that warrants depends on whether an
		// archive is installed at all.
		if (g_pak_mounted) {
			g_game_data_detail = "GAME.PAK IS MISSING DATA/SYSTEM.JSON";
			return GameDataStatus::Corrupt;
		}
		if (g_pak_found_but_invalid) {
			g_game_data_detail = "GAME.PAK IS PRESENT BUT UNREADABLE";
			return GameDataStatus::Corrupt;
		}
		return GameDataStatus::Missing;
	}

	// Present, so read it. This covers a truncated archive, a payload whose
	// offsets point past the end of the file, and a corrupt MVZ4 block, none
	// of which a stat() can see.
	std::string text;
	if (!read_file_text(system_json, text)) {
		g_game_data_detail = g_pak_mounted ? "CANNOT READ DATA/SYSTEM.JSON FROM GAME.PAK"
										   : "CANNOT READ DATA/SYSTEM.JSON";
		return GameDataStatus::Corrupt;
	}

	size_t first = text.find_first_not_of(" \t\r\n");
	if (first == std::string::npos || text[first] != '{') {
		g_game_data_detail = "DATA/SYSTEM.JSON IS NOT VALID GAME DATA";
		return GameDataStatus::Corrupt;
	}

	return GameDataStatus::Ok;
}

const std::string& game_dir() { return g_game_dir; }
const std::string& save_dir() { return g_save_dir; }
const std::string& shim_path() { return g_shim_path; }

std::string resolve_game_path(const std::string& rel_path) {
	std::string p = url_decode(rel_path);
	// Strip query string if any
	size_t q = p.find('?');
	if (q != std::string::npos) p = p.substr(0, q);

	if (p.empty()) return g_game_dir;
	// Already absolute or Vita device path
	if (p[0] == '/' || p.find(":/") != std::string::npos || p.find("ux0:") == 0 || p.find("app0:") == 0) {
		return p;
	}
	if (p.rfind("./", 0) == 0) p = p.substr(2);
	return g_game_dir + "/" + p;
}

bool file_exists(const std::string& full_path) {
	if (g_pak_mounted) {
		std::string key = to_pak_key(full_path);
		if (!key.empty()) {
			if (g_pak_index.find(key) != g_pak_index.end()) return true;
			// Also treat pre-decoded .mvtex textures as satisfying .png existence checks
			if (key.size() > 4 && key.compare(key.size() - 4, 4, ".png") == 0) {
				std::string mvtex_key = key.substr(0, key.size() - 4) + ".mvtex";
				if (g_pak_index.find(mvtex_key) != g_pak_index.end()) return true;
			}
		}
	}
	struct stat st {};
	return stat(full_path.c_str(), &st) == 0;
}

bool locate_file(const std::string& full_path, FileSlice& out) {
	if (g_pak_mounted) {
		std::string key = to_pak_key(full_path);
		if (!key.empty()) {
			auto it = g_pak_index.find(key);
			if (it != g_pak_index.end()) {
				out.path = g_pak_path;
				out.offset = it->second.offset;
				out.size = it->second.size;
				return true;
			}
		}
	}
	struct stat st {};
	if (stat(full_path.c_str(), &st) == 0 && st.st_size >= 0) {
		out.path = full_path;
		out.offset = 0;
		out.size = static_cast<uint64_t>(st.st_size);
		return true;
	}
	return false;
}

static bool maybe_decompress_mvz4_bytes(std::vector<uint8_t>& buf) {
	if (buf.size() < 8 || std::memcmp(buf.data(), "MVZ4", 4) != 0) return true;
	uint32_t raw_size = 0;
	std::memcpy(&raw_size, buf.data() + 4, 4);
	// Sanity cap (64 MB) to guard against malformed headers
	if (raw_size > 64u * 1024u * 1024u) return false;
	std::vector<uint8_t> raw(raw_size);
	if (raw_size > 0 && !lz4_decompress_block(buf.data() + 8, buf.size() - 8, raw.data(), raw_size)) {
		return false;
	}
	buf.swap(raw);
	return true;
}

static bool maybe_decompress_mvz4_text(std::string& buf) {
	if (buf.size() < 8 || std::memcmp(buf.data(), "MVZ4", 4) != 0) return true;
	uint32_t raw_size = 0;
	std::memcpy(&raw_size, buf.data() + 4, 4);
	if (raw_size > 64u * 1024u * 1024u) return false;
	std::string raw(raw_size, '\0');
	if (raw_size > 0 && !lz4_decompress_block(
			reinterpret_cast<const uint8_t*>(buf.data()) + 8,
			buf.size() - 8,
			reinterpret_cast<uint8_t*>(&raw[0]),
			raw_size)) {
		return false;
	}
	buf.swap(raw);
	return true;
}

static bool read_file_bytes_impl(const std::string& full_path, std::vector<uint8_t>& out) {
	if (g_pak_mounted) {
		std::string key = to_pak_key(full_path);
		if (!key.empty()) {
			auto it = g_pak_index.find(key);
			if (it != g_pak_index.end()) {
				const auto& e = it->second;
				out.resize(static_cast<size_t>(e.size));
				if (e.size > 0) {
#ifdef PLATFORM_VITA
					// sceIoPread takes an explicit offset and never touches a shared
					// file position, so concurrent reads on one fd are safe unlocked.
					// Holding g_pak_mu across the read made every reader queue behind
					// the largest one in flight: a multi-megabyte audio read stalled
					// 1 KB script loads for seconds, and the ImageLoader workers and
					// the main thread serialized against each other on every asset.
					SceUID fd = g_pak_fd.load(std::memory_order_acquire);
					if (fd >= 0) {
						int got = sceIoPread(fd, out.data(), static_cast<SceSize>(e.size), static_cast<SceOff>(e.offset));
						if (got != static_cast<int>(e.size)) {
							out.clear();
							return false;
						}
						if (!maybe_decompress_mvz4_bytes(out)) {
							out.clear();
							return false;
						}
						return true;
					}
#endif
					// stdio fallback: fseeko/fread share one file position, so it stays serialized.
					{
						std::lock_guard<std::mutex> lock(g_pak_mu);
						if (!g_pak_file ||
							fseeko(g_pak_file, static_cast<off_t>(e.offset), SEEK_SET) != 0 ||
							std::fread(out.data(), 1, static_cast<size_t>(e.size), g_pak_file) != static_cast<size_t>(e.size)) {
							out.clear();
							return false;
						}
					}
					if (!maybe_decompress_mvz4_bytes(out)) {
						out.clear();
						return false;
					}
				}
				return true;
			}
		}
	}
#ifdef PLATFORM_VITA
	// Direct sceIoOpen/sceIoRead bypasses newlib's 1 KB ifstream buffer (turns ~1,500
	// syscalls on a 1.5 MB .rpgsave load into a single contiguous read).
	SceUID fd = sceIoOpen(full_path.c_str(), SCE_O_RDONLY, 0);
	if (fd < 0) return false;
	SceOff end_off = sceIoLseek(fd, 0, SCE_SEEK_END);
	if (end_off < 0) {
		sceIoClose(fd);
		return false;
	}
	size_t sz = static_cast<size_t>(end_off);
	out.resize(sz);
	if (sz > 0) {
		sceIoLseek(fd, 0, SCE_SEEK_SET);
		size_t done = 0;
		while (done < sz) {
			int got = sceIoRead(fd, out.data() + done, static_cast<SceSize>(sz - done));
			if (got <= 0) {
				sceIoClose(fd);
				out.clear();
				return false;
			}
			done += static_cast<size_t>(got);
		}
	}
	sceIoClose(fd);
	return true;
#else
	std::ifstream f(full_path, std::ios::binary | std::ios::ate);
	if (!f) return false;
	std::streamsize size = f.tellg();
	if (size < 0) return false;
	out.resize(static_cast<size_t>(size));
	f.seekg(0, std::ios::beg);
	if (size > 0 && !f.read(reinterpret_cast<char*>(out.data()), size)) {
		out.clear();
		return false;
	}
	return true;
#endif
}

// Asset reads are plain std::vectors on the newlib heap, and an MVZ4 entry holds the
// compressed and decompressed copies at once: the biggest transients competing for arena.
static std::atomic<unsigned long long> g_read_bytes_total{0};
static std::atomic<size_t> g_read_bytes_largest{0};

bool read_file_bytes(const std::string& full_path, std::vector<uint8_t>& out) {
	if (!read_file_bytes_impl(full_path, out)) return false;
	size_t n = out.capacity();
	g_read_bytes_total.fetch_add(n, std::memory_order_relaxed);
	size_t cur = g_read_bytes_largest.load(std::memory_order_relaxed);
	while (n > cur && !g_read_bytes_largest.compare_exchange_weak(cur, n, std::memory_order_relaxed)) {
	}
	return true;
}

unsigned long long file_read_bytes_total() {
	return g_read_bytes_total.load(std::memory_order_relaxed);
}

size_t file_read_bytes_largest() {
	return g_read_bytes_largest.load(std::memory_order_relaxed);
}

bool read_file_text(const std::string& full_path, std::string& out) {
	if (g_pak_mounted) {
		std::string key = to_pak_key(full_path);
		if (!key.empty()) {
			auto it = g_pak_index.find(key);
			if (it != g_pak_index.end()) {
				const auto& e = it->second;
				out.resize(static_cast<size_t>(e.size));
				if (e.size > 0) {
#ifdef PLATFORM_VITA
					// Positional read, no shared state: safe without g_pak_mu. See read_file_bytes.
					SceUID fd = g_pak_fd.load(std::memory_order_acquire);
					if (fd >= 0) {
						int got = sceIoPread(fd, &out[0], static_cast<SceSize>(e.size), static_cast<SceOff>(e.offset));
						if (got != static_cast<int>(e.size)) {
							out.clear();
							return false;
						}
						if (!maybe_decompress_mvz4_text(out)) {
							out.clear();
							return false;
						}
						return true;
					}
#endif
					// stdio fallback: fseeko/fread share one file position, so it stays serialized.
					{
						std::lock_guard<std::mutex> lock(g_pak_mu);
						if (!g_pak_file || fseeko(g_pak_file, static_cast<off_t>(e.offset), SEEK_SET) != 0 ||
							std::fread(&out[0], 1, static_cast<size_t>(e.size), g_pak_file) != static_cast<size_t>(e.size)) {
							out.clear();
							return false;
						}
					}
					if (!maybe_decompress_mvz4_text(out)) {
						out.clear();
						return false;
					}
				}
				return true;
			}
		}
	}
	std::vector<uint8_t> bytes;
	if (!read_file_bytes(full_path, bytes)) return false;
	out.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
	return true;
}

bool write_file_bytes(const std::string& full_path, const uint8_t* data, size_t len) {
	size_t slash = full_path.find_last_of('/');
	if (slash != std::string::npos) {
		ensure_dir(full_path.substr(0, slash));
	}
#ifdef PLATFORM_VITA
	SceUID fd = sceIoOpen(full_path.c_str(), SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
	if (fd < 0) return false;
	size_t done = 0;
	while (done < len) {
		int written = sceIoWrite(fd, data + done, static_cast<SceSize>(len - done));
		if (written <= 0) {
			sceIoClose(fd);
			return false;
		}
		done += static_cast<size_t>(written);
	}
	return sceIoClose(fd) >= 0;
#else
	std::ofstream f(full_path, std::ios::binary | std::ios::trunc);
	if (!f) return false;
	if (len > 0) f.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(len));
	return f.good();
#endif
}

bool write_file_text(const std::string& full_path, const std::string& text) {
	return write_file_bytes(full_path, reinterpret_cast<const uint8_t*>(text.data()), text.size());
}

namespace {
std::mutex g_write_streams_mu;
#ifdef PLATFORM_VITA
std::unordered_map<int, SceUID> g_write_streams;
#else
std::unordered_map<int, FILE*> g_write_streams;
#endif
int g_next_write_stream_id = 1;
} // namespace

int open_write_stream(const std::string& full_path) {
	size_t slash = full_path.find_last_of('/');
	if (slash != std::string::npos) {
		ensure_dir(full_path.substr(0, slash));
	}
#ifdef PLATFORM_VITA
	SceUID fd = sceIoOpen(full_path.c_str(), SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
	if (fd < 0) return -1;
	std::lock_guard<std::mutex> lock(g_write_streams_mu);
	int id = g_next_write_stream_id++;
	g_write_streams[id] = fd;
	return id;
#else
	FILE* f = std::fopen(full_path.c_str(), "wb");
	if (!f) return -1;
	std::setvbuf(f, nullptr, _IOFBF, 65536);
	std::lock_guard<std::mutex> lock(g_write_streams_mu);
	int id = g_next_write_stream_id++;
	g_write_streams[id] = f;
	return id;
#endif
}

bool write_stream_chunk(int handle, const char* data, size_t len) {
#ifdef PLATFORM_VITA
	SceUID fd = -1;
	{
		std::lock_guard<std::mutex> lock(g_write_streams_mu);
		auto it = g_write_streams.find(handle);
		if (it == g_write_streams.end()) return false;
		fd = it->second;
	}
	size_t done = 0;
	while (done < len) {
		int written = sceIoWrite(fd, data + done, static_cast<SceSize>(len - done));
		if (written <= 0) return false;
		done += static_cast<size_t>(written);
	}
	return true;
#else
	FILE* f = nullptr;
	{
		std::lock_guard<std::mutex> lock(g_write_streams_mu);
		auto it = g_write_streams.find(handle);
		if (it == g_write_streams.end()) return false;
		f = it->second;
	}
	if (len == 0) return true;
	return std::fwrite(data, 1, len, f) == len;
#endif
}

bool close_write_stream(int handle) {
#ifdef PLATFORM_VITA
	SceUID fd = -1;
	{
		std::lock_guard<std::mutex> lock(g_write_streams_mu);
		auto it = g_write_streams.find(handle);
		if (it == g_write_streams.end()) return false;
		fd = it->second;
		g_write_streams.erase(it);
	}
	return sceIoClose(fd) >= 0;
#else
	FILE* f = nullptr;
	{
		std::lock_guard<std::mutex> lock(g_write_streams_mu);
		auto it = g_write_streams.find(handle);
		if (it == g_write_streams.end()) return false;
		f = it->second;
		g_write_streams.erase(it);
	}
	bool ok = (std::fflush(f) == 0) && (std::ferror(f) == 0);
	if (std::fclose(f) != 0) ok = false;
	return ok;
#endif
}

bool rename_file(const std::string& from_path, const std::string& to_path) {
	size_t slash = to_path.find_last_of('/');
	if (slash != std::string::npos) {
		ensure_dir(to_path.substr(0, slash));
	}
#ifdef PLATFORM_VITA
	if (sceIoRename(from_path.c_str(), to_path.c_str()) >= 0) return true;
	// Vita sceIoRename fails if destination already exists; remove and retry.
	sceIoRemove(to_path.c_str());
	return sceIoRename(from_path.c_str(), to_path.c_str()) >= 0;
#else
	return std::rename(from_path.c_str(), to_path.c_str()) == 0;
#endif
}

bool delete_file(const std::string& full_path) {
#ifdef PLATFORM_VITA
	return sceIoRemove(full_path.c_str()) >= 0;
#else
	return std::remove(full_path.c_str()) == 0;
#endif
}

double now_ms() {
	static const auto t0 = std::chrono::steady_clock::now();
	auto dt = std::chrono::steady_clock::now() - t0;
	return std::chrono::duration<double, std::milli>(dt).count();
}

static double g_frame_cap = 0.0;

void set_frame_cap(double fps) {
	// Clamped to something sane: a cap below 10 would make the game unplayable and
	// one above 60 cannot be presented on the Vita's 60 Hz display anyway.
	if (!(fps > 0.0)) {
		g_frame_cap = 0.0;
	} else if (fps < 10.0) {
		g_frame_cap = 10.0;
	} else if (fps > 60.0) {
		g_frame_cap = 60.0;
	} else {
		g_frame_cap = fps;
	}
	log_info("Frame cap set to %.1f FPS%s", g_frame_cap, g_frame_cap == 0.0 ? " (runtime default)" : "");
}

double frame_cap() {
	return g_frame_cap;
}

// Worker threads log too, and unsynchronized vfprintf spliced lines together mid-write.
static std::mutex g_log_mu;

void log_info(const char* fmt, ...) {
	std::lock_guard<std::mutex> lock(g_log_mu);
	va_list ap;
	va_start(ap, fmt);
	if (g_log_file) {
		va_list ap2;
		va_copy(ap2, ap);
		std::vfprintf(g_log_file, fmt, ap2);
		std::fputc('\n', g_log_file);
		std::fflush(g_log_file);
		va_end(ap2);
	}
	std::vfprintf(stdout, fmt, ap);
	std::fputc('\n', stdout);
	std::fflush(stdout);
	va_end(ap);
}

void log_error(const char* fmt, ...) {
	std::lock_guard<std::mutex> lock(g_log_mu);
	va_list ap;
	va_start(ap, fmt);
	if (g_log_file) {
		va_list ap2;
		va_copy(ap2, ap);
		std::fprintf(g_log_file, "[ERR] ");
		std::vfprintf(g_log_file, fmt, ap2);
		std::fputc('\n', g_log_file);
		std::fflush(g_log_file);
		va_end(ap2);
	}
	std::fprintf(stderr, "[ERR] ");
	std::vfprintf(stderr, fmt, ap);
	std::fputc('\n', stderr);
	std::fflush(stderr);
	va_end(ap);
}

} // namespace platform
