#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace platform {

void init(const std::string& game_dir_override = "", const std::string& pak_override = "");
void shutdown();
const std::string& game_dir();
const std::string& save_dir();
const std::string& shim_path();

struct FileSlice {
	std::string path;   // Real OS path (game.pak when mounted, or loose file path)
	uint64_t offset = 0;
	uint64_t size = 0;
};

std::string resolve_game_path(const std::string& rel_path);
bool file_exists(const std::string& full_path);

// True once a game.pak has been mounted by init(). Loose game files are still
// usable without one, so this is not on its own a failure -- see
// game_data_status().
bool pak_mounted();

enum class GameDataStatus {
	Ok,       // Game data is reachable and its mandatory file reads back cleanly
	Missing,  // Nothing installed: no game.pak on disk and no loose game data
	Corrupt,  // Something is installed but unusable
};

// Whether the game's own data is usable, from game.pak or from loose files.
//
// Probes data/System.json: it is the one file both bundle.py and Scene_Boot
// treat as mandatory, and unlike js/ (AOT-compiled into eboot.bin and
// deliberately absent from the archive) its absence always means the player
// has no game data. The probe reads it rather than just stat-ing it, so a
// truncated archive or a bad MVZ4 block is caught here as Corrupt instead of
// surfacing later as an unexplained black screen.
//
// Corrupt covers: a game.pak that exists but would not mount (bad MVPAK
// header, truncated TOC), a pak that mounts but has no data/System.json, and
// a System.json that cannot be read or does not look like JSON.
GameDataStatus game_data_status();

// Human-readable detail for the most recent game_data_status() call, e.g.
// "GAME.PAK IS PRESENT BUT UNREADABLE". Uppercase and free of punctuation the
// pre-boot error screen cannot render. Empty when the status is Ok.
const std::string& game_data_detail();
bool locate_file(const std::string& full_path, FileSlice& out);
bool read_file_bytes(const std::string& full_path, std::vector<uint8_t>& out);
// Cumulative bytes, and the largest single read, allocated for asset reads on the newlib
// heap. Diagnostics for the MemProf log line.
unsigned long long file_read_bytes_total();
size_t file_read_bytes_largest();
bool read_file_text(const std::string& full_path, std::string& out);
bool write_file_bytes(const std::string& full_path, const uint8_t* data, size_t len);
bool write_file_text(const std::string& full_path, const std::string& text);
int open_write_stream(const std::string& full_path);
bool write_stream_chunk(int handle, const char* data, size_t len);
bool close_write_stream(int handle);
bool rename_file(const std::string& from_path, const std::string& to_path);
bool delete_file(const std::string& full_path);
void ensure_dir(const std::string& dir_path);

double now_ms();
// format(printf) so a mismatched specifier is a compile error rather than a corrupt
// diagnostic line: these are varargs, so nothing else checks them.
void log_info(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void log_error(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// Target frames per second for the main loop. 0 means "use the runtime default"
// (60). Set from JS via __native.setFrameCap (MV.config.frameCap).
void set_frame_cap(double fps);
double frame_cap();

} // namespace platform
