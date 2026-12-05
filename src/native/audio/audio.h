#pragma once

#include "platform/platform.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <string>
#include <unordered_map>
#include <vector>

struct stb_vorbis;

class AudioEngine {
public:
	AudioEngine() = default;
	~AudioEngine();

	bool init(bool headless);
	void shutdown();

	int load(const std::string& full_path);
	bool play(int id, bool loop, float volume, float pitch, float pan, float offset_sec);
	void stop(int id);
	void update(int id, float volume, float pitch, float pan);
	void unload(int id);
	bool is_playing(int id);
	float get_position(int id);
	size_t memory_bytes() const;

private:
	// Owned via shared_ptr so the background streamer thread can decode from
	// FILE* / stb_vorbis without ever holding AudioEngine::mu_.
	// The SDL audio callback (mix) only reads pcm_ring via lock-free atomics.
	struct StreamState {
		std::mutex dec_mu;
		FILE* file = nullptr;
		std::unique_ptr<char[]> io_buf;
		size_t io_buf_size = 0;
		stb_vorbis* vorbis = nullptr;

		std::unique_ptr<int16_t[]> pcm_ring; // ring_cap * 2 int16_t stereo samples
		size_t ring_cap = 0;                 // power of 2
		std::atomic<uint64_t> write_pos{0};
		std::atomic<uint64_t> read_pos{0};
		std::atomic<bool> active{false};
		std::atomic<bool> loop{false};
		std::atomic<bool> eof{false};
		std::atomic<bool> closed{false};

		~StreamState();
		void close_locked();
		void close();
		size_t buffered_frames() const;
		size_t decode_into_ring_locked(size_t max_frames, int16_t* tmp, size_t tmp_frames);
		int read_pcm(int16_t* dst, int want_frames, bool& out_eof);
	};

	struct Sound {
		// Decoded-PCM path (small, frequently retriggered SEs: footsteps, UI clicks).
		std::shared_ptr<const std::vector<int16_t>> pcm;
		// In-memory path (small SEs <= kSeCacheMaxFileBytes)
		std::shared_ptr<const std::vector<uint8_t>> ogg_data;
		stb_vorbis* vorbis = nullptr;
		// Async streaming path (large BGM/BGS/ME > kSeCacheMaxFileBytes)
		bool is_streamed = false;
		platform::FileSlice stream_slice;
		std::shared_ptr<StreamState> stream;

		int channels = 2;
		int sample_rate = 44100;
		bool playing = false;
		bool loop = false;
		uint64_t played_frames = 0;
		uint64_t total_frames = 0;
		uint64_t last_used_seq = 0;
		float volume = 1.0f;
		float pitch = 1.0f;
		float pan = 0.0f;
		// Resampler state (for non-44.1kHz files or pitch != 1.0)
		double frac_pos = 0.0;
		int16_t tail[8] = {}; // up to 4 leftover stereo frames for seamless boundary interpolation
		int tail_frames = 0;
	};

	struct SeCacheEntry {
		std::shared_ptr<const std::vector<uint8_t>> data;
		uint64_t last_used_seq = 0;
	};

	struct PcmCacheEntry {
		std::shared_ptr<const std::vector<int16_t>> pcm;
		int sample_rate = 44100;
		uint64_t last_used_seq = 0;
	};

	struct LoadStats {
		uint32_t count = 0;
		uint32_t slow = 0;      // loads over kSlowLoadMs
		uint32_t decodes = 0;   // loads that had to run stb_vorbis
		double total_ms = 0.0;
		double max_ms = 0.0;
		std::string worst_path;
	};

	static void sdl_callback(void* userdata, uint8_t* stream, int len);
	static void* stream_trampoline(void* arg);
	static bool open_stream_state(const platform::FileSlice& slice,
	                              StreamState& st,
	                              int& out_channels,
	                              int& out_sample_rate,
	                              uint64_t& out_total_frames,
	                              int& out_err);
	static std::shared_ptr<const std::vector<int16_t>> decode_to_pcm(
		const std::vector<uint8_t>& ogg, int& out_sample_rate);
	std::string record_load_locked(double ms, bool decoded, const std::string& path);

	void stream_loop();
	void mix(int16_t* out, int frames);
	void close_sound(Sound& s, std::vector<std::shared_ptr<StreamState>>& deferred_close);
	void evict_stopped_locked(std::vector<std::shared_ptr<StreamState>>& deferred_close);

	bool headless_ = false;
	uint32_t dev_id_ = 0;
	int out_freq_ = 44100;
	int next_id_ = 1;
	uint64_t seq_ = 1;
	mutable std::mutex mu_;
	std::unordered_map<int, std::unique_ptr<Sound>> sounds_;
	std::unordered_map<std::string, SeCacheEntry> se_cache_;
	size_t se_cache_bytes_ = 0;
	std::unordered_map<std::string, PcmCacheEntry> pcm_cache_;
	size_t pcm_cache_bytes_ = 0;
	LoadStats load_stats_;
	std::vector<int16_t> scratch_;
	std::vector<float> acc_;

	// Background OGG -> PCM streamer thread
	pthread_t stream_thread_{};
	bool stream_thread_started_ = false;
	std::mutex stream_cv_mu_;
	std::condition_variable stream_cv_;
	std::atomic<bool> stream_running_{false};
	std::atomic<bool> stream_wake_{false};
};
