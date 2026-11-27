#include "platform.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sys/stat.h>

#ifdef PLATFORM_VITA
#include <psp2/io/stat.h>
#include <psp2/power.h>
#endif

namespace platform {

static std::string g_game_dir;
static std::string g_save_dir;
static std::string g_shim_path;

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

void init(const std::string& game_dir_override) {
#ifdef PLATFORM_VITA
    // Boost Vita clocks to max (444MHz CPU / 222MHz GPU) for RPG Maker MV JS performance
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);

    g_game_dir = game_dir_override.empty() ? "ux0:data/fearandhunger/www" : game_dir_override;
    g_save_dir = "ux0:data/fearandhunger/save";
    g_shim_path = "app0:bootstrap.js";
#else
    g_game_dir = game_dir_override.empty() ? "build/game_data" : game_dir_override;
    g_save_dir = g_game_dir + "/save";
    g_shim_path = "src/shim/bootstrap.js";
#endif
    ensure_dir(g_save_dir);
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
    struct stat st {};
    return stat(full_path.c_str(), &st) == 0;
}

bool read_file_bytes(const std::string& full_path, std::vector<uint8_t>& out) {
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
}

bool read_file_text(const std::string& full_path, std::string& out) {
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
    std::ofstream f(full_path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    if (len > 0) f.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(len));
    return f.good();
}

bool write_file_text(const std::string& full_path, const std::string& text) {
    return write_file_bytes(full_path, reinterpret_cast<const uint8_t*>(text.data()), text.size());
}

bool delete_file(const std::string& full_path) {
    return std::remove(full_path.c_str()) == 0;
}

double now_ms() {
    static const auto t0 = std::chrono::steady_clock::now();
    auto dt = std::chrono::steady_clock::now() - t0;
    return std::chrono::duration<double, std::milli>(dt).count();
}

void log_info(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(stdout, fmt, ap);
    std::fputc('\n', stdout);
    std::fflush(stdout);
    va_end(ap);
}

void log_error(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::fprintf(stderr, "[ERR] ");
    std::vfprintf(stderr, fmt, ap);
    std::fputc('\n', stderr);
    std::fflush(stderr);
    va_end(ap);
}

} // namespace platform
