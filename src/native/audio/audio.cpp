#include "audio/audio.h"
#include "platform/platform.h"
#include "vita_config.h"

#include <SDL.h>
#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>
#include <unordered_set>

#ifdef PLATFORM_VITA
#include <psp2/kernel/threadmgr.h>
#endif

#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

using mv_config::kSeCacheMaxFileBytes;
using mv_config::kSeCacheMaxTotalBytes;
using mv_config::kSeCacheMaxEntries;
using mv_config::kStoppedAudioMaxBytes;
using mv_config::kAudioStreamBufBytes;
using mv_config::kAudioStreamRingFrames;
using mv_config::kAudioStreamStackBytes;
using mv_config::kMaxActiveSounds;
using mv_config::kSePcmMaxSrcBytes;
using mv_config::kSePcmMaxEntryBytes;
using mv_config::kSePcmCacheMaxBytes;
using mv_config::kSePcmCacheMaxEntries;

namespace {
constexpr double kSlowLoadMs = 4.0;
constexpr uint32_t kLoadStatsInterval = 64;
} // namespace

std::shared_ptr<const std::vector<int16_t>> AudioEngine::decode_to_pcm(
	const std::vector<uint8_t>& ogg, int& out_sample_rate) {
	int channels = 0;
	int sample_rate = 0;
	short* raw = nullptr;
	// Returns frames (samples per channel), interleaved across `channels`.
	int frames = stb_vorbis_decode_memory(ogg.data(), static_cast<int>(ogg.size()),
	                                      &channels, &sample_rate, &raw);
	if (frames <= 0 || !raw) {
		if (raw) std::free(raw);
		return nullptr;
	}
	// Anything other than mono/stereo keeps the streaming Vorbis path.
	if (channels != 1 && channels != 2) {
		std::free(raw);
		return nullptr;
	}
	const size_t out_bytes = static_cast<size_t>(frames) * 2 * sizeof(int16_t);
	if (out_bytes > kSePcmMaxEntryBytes) {
		std::free(raw);
		return nullptr;
	}
	std::shared_ptr<std::vector<int16_t>> pcm;
	try {
		pcm = std::make_shared<std::vector<int16_t>>(static_cast<size_t>(frames) * 2);
	} catch (const std::bad_alloc&) {
		std::free(raw);
		return nullptr;
	}
	if (channels == 2) {
		std::memcpy(pcm->data(), raw, out_bytes);
	} else {
		for (int i = 0; i < frames; ++i) {
			(*pcm)[static_cast<size_t>(i) * 2 + 0] = raw[i];
			(*pcm)[static_cast<size_t>(i) * 2 + 1] = raw[i];
		}
	}
	std::free(raw);
	out_sample_rate = sample_rate > 0 ? sample_rate : 44100;
	return pcm;
}

std::string AudioEngine::record_load_locked(double ms, bool decoded, const std::string& path) {
	LoadStats& st = load_stats_;
	st.count++;
	st.total_ms += ms;
	if (decoded) st.decodes++;
	if (ms > kSlowLoadMs) st.slow++;
	if (ms > st.max_ms) {
		st.max_ms = ms;
		st.worst_path = path;
	}
	if (st.count < kLoadStatsInterval) return std::string();

	// Format here (cheap, no I/O); the caller logs it after releasing mu_.
	char buf[320];
	std::snprintf(buf, sizeof(buf),
	              "AudioProf: %u loads, mean=%.1fms slow(>%.0fms)=%u vorbisDecodes=%u "
	              "max=%.1fms(%s) | pcmCache=%u/%uKB seCache=%u/%uKB",
	              st.count, st.total_ms / st.count, kSlowLoadMs, st.slow, st.decodes,
	              st.max_ms, st.worst_path.c_str(),
	              static_cast<unsigned>(pcm_cache_.size()),
	              static_cast<unsigned>(pcm_cache_bytes_ / 1024),
	              static_cast<unsigned>(se_cache_.size()),
	              static_cast<unsigned>(se_cache_bytes_ / 1024));
	st = LoadStats{};
	return std::string(buf);
}

// --- StreamState ---

AudioEngine::StreamState::~StreamState() {
	close();
}

void AudioEngine::StreamState::close_locked() {
	active.store(false, std::memory_order_relaxed);
	closed.store(true, std::memory_order_release);
	if (vorbis) {
		stb_vorbis_close(vorbis);
		vorbis = nullptr;
	}
	if (file) {
		std::fclose(file);
		file = nullptr;
	}
	io_buf.reset();
	io_buf_size = 0;
	pcm_ring.reset();
	ring_cap = 0;
}

void AudioEngine::StreamState::close() {
	active.store(false, std::memory_order_relaxed);
	closed.store(true, std::memory_order_release);
	std::lock_guard<std::mutex> lk(dec_mu);
	close_locked();
}

size_t AudioEngine::StreamState::buffered_frames() const {
	uint64_t r = read_pos.load(std::memory_order_relaxed);
	uint64_t w = write_pos.load(std::memory_order_acquire);
	return (w > r) ? static_cast<size_t>(w - r) : 0;
}

size_t AudioEngine::StreamState::decode_into_ring_locked(size_t max_frames, int16_t* tmp, size_t tmp_frames) {
	if (!vorbis || !pcm_ring || ring_cap == 0 || closed.load(std::memory_order_relaxed)) return 0;

	const size_t mask = ring_cap - 1;
	uint64_t r = read_pos.load(std::memory_order_acquire);
	uint64_t w = write_pos.load(std::memory_order_relaxed);
	size_t used = (w >= r) ? static_cast<size_t>(w - r) : 0;
	size_t free_frames = (used < ring_cap) ? (ring_cap - used) : 0;
	size_t budget = std::min(free_frames, max_frames);
	size_t produced = 0;

	while (budget > 0 && !closed.load(std::memory_order_relaxed) && !eof.load(std::memory_order_relaxed)) {
		size_t chunk = std::min(budget, tmp_frames);
		int got = stb_vorbis_get_samples_short_interleaved(
			vorbis, 2, tmp, static_cast<int>(chunk * 2));
		if (got <= 0) {
			if (loop.load(std::memory_order_relaxed)) {
				stb_vorbis_seek_start(vorbis);
				got = stb_vorbis_get_samples_short_interleaved(
					vorbis, 2, tmp, static_cast<int>(chunk * 2));
				if (got <= 0) {
					eof.store(true, std::memory_order_release);
					break;
				}
			} else {
				eof.store(true, std::memory_order_release);
				break;
			}
		}

		size_t n = static_cast<size_t>(got);
		size_t idx = static_cast<size_t>(w & mask);
		size_t first = std::min(n, ring_cap - idx);
		std::memcpy(pcm_ring.get() + idx * 2, tmp, first * 2 * sizeof(int16_t));
		if (n > first) {
			std::memcpy(pcm_ring.get(), tmp + first * 2, (n - first) * 2 * sizeof(int16_t));
		}
		w += n;
		write_pos.store(w, std::memory_order_release);
		produced += n;
		budget -= n;
	}
	return produced;
}

int AudioEngine::StreamState::read_pcm(int16_t* dst, int want_frames, bool& out_eof) {
	out_eof = false;
	if (!pcm_ring || ring_cap == 0 || want_frames <= 0) return 0;

	const size_t mask = ring_cap - 1;
	uint64_t r = read_pos.load(std::memory_order_relaxed);
	uint64_t w = write_pos.load(std::memory_order_acquire);
	size_t avail = (w > r) ? static_cast<size_t>(w - r) : 0;
	if (avail == 0) {
		out_eof = eof.load(std::memory_order_acquire);
		return 0;
	}

	size_t take = std::min<size_t>(avail, static_cast<size_t>(want_frames));
	size_t idx = static_cast<size_t>(r & mask);
	size_t first = std::min(take, ring_cap - idx);
	std::memcpy(dst, pcm_ring.get() + idx * 2, first * 2 * sizeof(int16_t));
	if (take > first) {
		std::memcpy(dst + first * 2, pcm_ring.get(), (take - first) * 2 * sizeof(int16_t));
	}
	read_pos.store(r + take, std::memory_order_release);
	return static_cast<int>(take);
}

// --- AudioEngine ---

AudioEngine::~AudioEngine() {
	shutdown();
}

bool AudioEngine::init(bool headless) {
	headless_ = headless;
	if (headless_) return true;

	if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) {
		platform::log_error("SDL_InitSubSystem(AUDIO) failed: %s", SDL_GetError());
		return false;
	}

	SDL_AudioSpec want{}, have{};
	want.freq = 44100;
	want.format = AUDIO_S16SYS;
	want.channels = 2;
	want.samples = mv_config::kAudioBufferSamples;
	want.callback = &AudioEngine::sdl_callback;
	want.userdata = this;

	dev_id_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
	if (dev_id_ == 0) {
		platform::log_error("SDL_OpenAudioDevice failed: %s", SDL_GetError());
		return false;
	}
	out_freq_ = have.freq > 0 ? have.freq : 44100;
	size_t max_frames = static_cast<size_t>(std::max<int>(have.samples, 2048));
	// Allocate enough scratch for up to 4x pitch resampling without ever allocating in the audio callback
	scratch_.resize((max_frames * 4 + 16) * 2);
	acc_.resize(max_frames * 2);

	// Start dedicated background OGG -> PCM streamer thread so SDL's audio callback
	// never performs disk I/O or Vorbis decoding for large BGM/BGS tracks.
	stream_running_.store(true, std::memory_order_release);
	pthread_attr_t attr;
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, kAudioStreamStackBytes);
	if (pthread_create(&stream_thread_, &attr, &AudioEngine::stream_trampoline, this) == 0) {
		stream_thread_started_ = true;
	} else {
		stream_running_.store(false, std::memory_order_release);
		platform::log_error("AudioEngine: failed to start streamer thread");
	}
	pthread_attr_destroy(&attr);

	SDL_PauseAudioDevice(dev_id_, 0);
	platform::log_info("Audio initialized (%dHz %dch samples=%u async-streaming)",
					   out_freq_, static_cast<int>(have.channels), static_cast<unsigned>(have.samples));
	return true;
}

void* AudioEngine::stream_trampoline(void* arg) {
	static_cast<AudioEngine*>(arg)->stream_loop();
	return nullptr;
}

void AudioEngine::stream_loop() {
#ifdef PLATFORM_VITA
	// Boost above default pthread / ImageLoader priority (0xA0), below SDL audio out (0x40),
	// so scene-transition SD/CPU bursts don't starve the BGM PCM ring buffer.
	sceKernelChangeThreadPriority(0, 0x60);
#endif
	constexpr size_t kChunkFrames = 2048;
	std::vector<int16_t> tmp(kChunkFrames * 2);
	std::vector<std::shared_ptr<StreamState>> active_streams;

	while (stream_running_.load(std::memory_order_acquire)) {
		stream_wake_.store(false, std::memory_order_relaxed);
		active_streams.clear();
		{
			std::lock_guard<std::mutex> lock(mu_);
			for (const auto& kv : sounds_) {
				if (kv.second && kv.second->is_streamed && kv.second->stream &&
					kv.second->stream->active.load(std::memory_order_relaxed)) {
					active_streams.push_back(kv.second->stream);
				}
			}
		}

		bool did_work = false;
		for (auto& st : active_streams) {
			if (!stream_running_.load(std::memory_order_relaxed)) break;
			if (!st || st->closed.load(std::memory_order_acquire) ||
				!st->active.load(std::memory_order_relaxed) ||
				st->eof.load(std::memory_order_relaxed)) {
				continue;
			}
			std::lock_guard<std::mutex> dec_lk(st->dec_mu);
			if (st->closed.load(std::memory_order_relaxed) ||
				!st->active.load(std::memory_order_relaxed) ||
				st->eof.load(std::memory_order_relaxed)) {
				continue;
			}
			size_t free_frames = (st->ring_cap > st->buffered_frames())
				? (st->ring_cap - st->buffered_frames())
				: 0;
			if (free_frames >= 1024) {
				// Refill up to 8192 frames (~185 ms) per pass so multiple streams stay balanced
				size_t target = std::min<size_t>(free_frames, 8192);
				if (st->decode_into_ring_locked(target, tmp.data(), kChunkFrames) > 0) {
					did_work = true;
				}
			}
		}
		active_streams.clear();

		if (!did_work && stream_running_.load(std::memory_order_acquire)) {
			std::unique_lock<std::mutex> lk(stream_cv_mu_);
			stream_cv_.wait_for(lk, std::chrono::milliseconds(15), [this]() {
				return !stream_running_.load(std::memory_order_acquire) ||
					   stream_wake_.load(std::memory_order_acquire);
			});
		}
	}
}

void AudioEngine::close_sound(Sound& s, std::vector<std::shared_ptr<StreamState>>& deferred_close) {
	if (s.vorbis) {
		stb_vorbis_close(s.vorbis);
		s.vorbis = nullptr;
	}
	if (s.stream) {
		s.stream->active.store(false, std::memory_order_relaxed);
		s.stream->closed.store(true, std::memory_order_release);
		deferred_close.push_back(std::move(s.stream));
	}
}

bool AudioEngine::open_stream_state(const platform::FileSlice& slice,
                                    StreamState& st,
                                    int& out_channels,
                                    int& out_sample_rate,
                                    uint64_t& out_total_frames,
                                    int& out_err) {
	out_channels = 2;
	out_sample_rate = 44100;
	out_total_frames = 0;
	out_err = 0;

	if (slice.path.empty() || slice.size == 0) return false;
	// stb_vorbis_open_file_section uses 32-bit long ftell/fseek on 32-bit Vita
	if (slice.offset + slice.size > static_cast<uint64_t>(INT32_MAX)) return false;

	FILE* f = std::fopen(slice.path.c_str(), "rb");
	if (!f) return false;

	auto buf = std::make_unique<char[]>(kAudioStreamBufBytes);
	std::setvbuf(f, buf.get(), _IOFBF, kAudioStreamBufBytes);

	if (std::fseek(f, static_cast<long>(slice.offset), SEEK_SET) != 0) {
		std::fclose(f);
		return false;
	}

	int err = 0;
	stb_vorbis* v = stb_vorbis_open_file_section(
		f, 0, &err, nullptr, static_cast<unsigned int>(slice.size));
	if (!v) {
		out_err = err;
		std::fclose(f);
		return false;
	}

	stb_vorbis_info info = stb_vorbis_get_info(v);
	out_channels = info.channels > 0 ? info.channels : 2;
	out_sample_rate = info.sample_rate > 0 ? static_cast<int>(info.sample_rate) : 44100;
	out_total_frames = static_cast<uint64_t>(stb_vorbis_stream_length_in_samples(v));

	st.pcm_ring = std::make_unique<int16_t[]>(kAudioStreamRingFrames * 2);
	st.ring_cap = kAudioStreamRingFrames;
	st.file = f;
	st.io_buf = std::move(buf);
	st.io_buf_size = kAudioStreamBufBytes;
	st.vorbis = v;
	st.write_pos.store(0, std::memory_order_relaxed);
	st.read_pos.store(0, std::memory_order_relaxed);
	st.active.store(false, std::memory_order_relaxed);
	st.eof.store(false, std::memory_order_relaxed);
	st.closed.store(false, std::memory_order_relaxed);
	return true;
}

void AudioEngine::shutdown() {
	if (dev_id_ != 0) {
		SDL_CloseAudioDevice(dev_id_);
		dev_id_ = 0;
	}
	if (stream_thread_started_) {
		stream_running_.store(false, std::memory_order_release);
		stream_cv_.notify_all();
		pthread_join(stream_thread_, nullptr);
		stream_thread_started_ = false;
	}
	std::vector<std::shared_ptr<StreamState>> deferred_close;
	{
		std::lock_guard<std::mutex> lock(mu_);
		for (auto& kv : sounds_) {
			if (kv.second) close_sound(*kv.second, deferred_close);
		}
		sounds_.clear();
		se_cache_.clear();
		se_cache_bytes_ = 0;
		pcm_cache_.clear();
		pcm_cache_bytes_ = 0;
	}
	for (auto& st : deferred_close) {
		if (st) st->close();
	}
}

void AudioEngine::evict_stopped_locked(std::vector<std::shared_ptr<StreamState>>& deferred_close) {
	size_t stopped_bytes = 0;
	for (auto& kv : sounds_) {
		auto& s = kv.second;
		if (!s || s->playing) continue;
		// Reclaim FILE*, stb_vorbis, and PCM ring of any stopped streamed sound
		// (e.g., a non-looping ME that finished naturally).
		if (s->is_streamed && s->stream) {
			close_sound(*s, deferred_close);
		}
		if (s->ogg_data) {
			if (s->ogg_data.use_count() == 1) {
				stopped_bytes += s->ogg_data->size();
			}
		}
	}

	while (sounds_.size() > kMaxActiveSounds || stopped_bytes > kStoppedAudioMaxBytes) {
		auto victim = sounds_.end();
		uint64_t oldest = UINT64_MAX;
		for (auto it = sounds_.begin(); it != sounds_.end(); ++it) {
			if (!it->second || it->second->playing) continue;
			if (it->second->last_used_seq < oldest) {
				oldest = it->second->last_used_seq;
				victim = it;
			}
		}
		if (victim == sounds_.end()) break;
		if (victim->second->ogg_data && victim->second->ogg_data.use_count() == 1) {
			size_t sz = victim->second->ogg_data->size();
			stopped_bytes = (stopped_bytes >= sz) ? (stopped_bytes - sz) : 0;
		}
		close_sound(*victim->second, deferred_close);
		sounds_.erase(victim);
	}
}

int AudioEngine::load(const std::string& full_path) {
	if (headless_) return next_id_++;

	const double load_t0 = platform::now_ms();
	std::vector<std::shared_ptr<StreamState>> deferred_close;
	try {
		std::shared_ptr<const std::vector<uint8_t>> ogg_ptr;
		std::shared_ptr<const std::vector<int16_t>> pcm_ptr;
		int pcm_rate = 44100;
		{
			std::lock_guard<std::mutex> lock(mu_);
			evict_stopped_locked(deferred_close);
			// Decoded PCM first: a hit here skips stb_vorbis entirely, which is the
			// whole point (MV builds a new WebAudio per playSe, so a footstep would
			// otherwise rebuild Vorbis codebooks on the main thread once per tile).
			auto pit = pcm_cache_.find(full_path);
			if (pit != pcm_cache_.end()) {
				pit->second.last_used_seq = seq_++;
				pcm_ptr = pit->second.pcm;
				pcm_rate = pit->second.sample_rate;
			} else {
				auto it = se_cache_.find(full_path);
				if (it != se_cache_.end()) {
					it->second.last_used_seq = seq_++;
					ogg_ptr = it->second.data;
				}
			}
		}
		for (auto& st : deferred_close) {
			if (st) st->close();
		}
		deferred_close.clear();

		if (pcm_ptr) {
			auto s = std::make_unique<Sound>();
			s->pcm = pcm_ptr;
			s->channels = 2;
			s->sample_rate = pcm_rate;
			s->total_frames = pcm_ptr->size() / 2;
			int id = 0;
			std::string prof;
			{
				std::lock_guard<std::mutex> lock(mu_);
				s->last_used_seq = seq_++;
				evict_stopped_locked(deferred_close);
				id = next_id_++;
				sounds_[id] = std::move(s);
				prof = record_load_locked(platform::now_ms() - load_t0, false, full_path);
			}
			if (!prof.empty()) platform::log_info("%s", prof.c_str());
			for (auto& st : deferred_close) {
				if (st) st->close();
			}
			return id;
		}

		if (!ogg_ptr) {
			// Stream large OGGs (BGM/BGS/ME > 256 KB) via background PCM ring-buffer thread
			// instead of holding 5-11 MB of compressed audio in Newlib heap.
			platform::FileSlice slice;
			if (stream_thread_started_ &&
				platform::locate_file(full_path, slice) &&
				slice.size > kSeCacheMaxFileBytes &&
				slice.offset + slice.size <= static_cast<uint64_t>(INT32_MAX)) {
				auto st = std::make_shared<StreamState>();
				int ch = 2;
				int sr = 44100;
				uint64_t total_frames = 0;
				int err = 0;
				if (!open_stream_state(slice, *st, ch, sr, total_frames, err)) {
					platform::log_error("stb_vorbis_open_file_section failed (%d) for %s", err, full_path.c_str());
					return 0;
				}
				auto s = std::make_unique<Sound>();
				s->is_streamed = true;
				s->stream_slice = std::move(slice);
				s->stream = std::move(st);
				s->channels = ch;
				s->sample_rate = sr;
				s->total_frames = total_frames;

				int id = 0;
				{
					std::lock_guard<std::mutex> lock(mu_);
					s->last_used_seq = seq_++;
					evict_stopped_locked(deferred_close);
					id = next_id_++;
					sounds_[id] = std::move(s);
				}
				for (auto& old_st : deferred_close) {
					if (old_st) old_st->close();
				}
				return id;
			}

			auto bytes = std::make_shared<std::vector<uint8_t>>();
			if (!platform::read_file_bytes(full_path, *bytes) || bytes->empty()) {
				return 0;
			}
			ogg_ptr = bytes;

			// Cache small SE files (footsteps, UI clicks, battle SFX) to avoid repeated game.pak reads
			if (bytes->size() <= kSeCacheMaxFileBytes) {
				std::lock_guard<std::mutex> lock(mu_);
				while ((se_cache_.size() >= kSeCacheMaxEntries ||
						se_cache_bytes_ + bytes->size() > kSeCacheMaxTotalBytes) &&
					   !se_cache_.empty()) {
					auto victim = se_cache_.begin();
					for (auto it = se_cache_.begin(); it != se_cache_.end(); ++it) {
						if (it->second.last_used_seq < victim->second.last_used_seq) {
							victim = it;
						}
					}
					se_cache_bytes_ -= victim->second.data->size();
					se_cache_.erase(victim);
				}
				se_cache_[full_path] = SeCacheEntry{ogg_ptr, seq_++};
				se_cache_bytes_ += bytes->size();
			}
		}

		// Small enough to be worth decoding once and caching as PCM. Every later play
		// of this path then costs a shared_ptr copy instead of a Vorbis setup parse.
		// Decoded outside mu_: this is the slow call we are trying to stop repeating.
		if (ogg_ptr->size() <= kSePcmMaxSrcBytes) {
			int rate = 44100;
			auto pcm = decode_to_pcm(*ogg_ptr, rate);
			if (pcm) {
				const size_t pcm_bytes = pcm->size() * sizeof(int16_t);
				auto s = std::make_unique<Sound>();
				s->pcm = pcm;
				s->channels = 2;
				s->sample_rate = rate;
				s->total_frames = pcm->size() / 2;

				int id = 0;
				std::string prof;
				{
					std::lock_guard<std::mutex> lock(mu_);
					while ((pcm_cache_.size() >= kSePcmCacheMaxEntries ||
							pcm_cache_bytes_ + pcm_bytes > kSePcmCacheMaxBytes) &&
						   !pcm_cache_.empty()) {
						auto victim = pcm_cache_.begin();
						for (auto it = pcm_cache_.begin(); it != pcm_cache_.end(); ++it) {
							if (it->second.last_used_seq < victim->second.last_used_seq) {
								victim = it;
							}
						}
						pcm_cache_bytes_ -= victim->second.pcm->size() * sizeof(int16_t);
						pcm_cache_.erase(victim);
					}
					if (pcm_cache_bytes_ + pcm_bytes <= kSePcmCacheMaxBytes) {
						pcm_cache_[full_path] = PcmCacheEntry{pcm, rate, seq_++};
						pcm_cache_bytes_ += pcm_bytes;
					}
					s->last_used_seq = seq_++;
					evict_stopped_locked(deferred_close);
					id = next_id_++;
					sounds_[id] = std::move(s);
					prof = record_load_locked(platform::now_ms() - load_t0, true, full_path);
				}
				if (!prof.empty()) platform::log_info("%s", prof.c_str());
				for (auto& st : deferred_close) {
					if (st) st->close();
				}
				return id;
			}
			// Not decodable or too large once expanded: fall through to the Vorbis path.
		}

		// Open stb_vorbis ONCE outside the audio mutex
		int err = 0;
		stb_vorbis* v = stb_vorbis_open_memory(
			ogg_ptr->data(), static_cast<int>(ogg_ptr->size()), &err, nullptr);
		if (!v) {
			platform::log_error("stb_vorbis_open_memory failed (%d) for %s", err, full_path.c_str());
			return 0;
		}
		stb_vorbis_info info = stb_vorbis_get_info(v);

		auto s = std::make_unique<Sound>();
		s->ogg_data = std::move(ogg_ptr);
		s->vorbis = v;
		s->channels = info.channels > 0 ? info.channels : 2;
		s->sample_rate = info.sample_rate > 0 ? static_cast<int>(info.sample_rate) : 44100;

		int id = 0;
		std::string prof;
		{
			std::lock_guard<std::mutex> lock(mu_);
			s->last_used_seq = seq_++;
			evict_stopped_locked(deferred_close);
			id = next_id_++;
			sounds_[id] = std::move(s);
			prof = record_load_locked(platform::now_ms() - load_t0, true, full_path);
		}
		if (!prof.empty()) platform::log_info("%s", prof.c_str());
		for (auto& old_st : deferred_close) {
			if (old_st) old_st->close();
		}
		return id;
	} catch (const std::bad_alloc&) {
		platform::log_error("AudioEngine::load: OOM loading %s", full_path.c_str());
		return 0;
	}
}

bool AudioEngine::play(int id, bool loop, float volume, float pitch, float pan, float offset_sec) {
	if (headless_) return true;

	std::shared_ptr<StreamState> st;
	platform::FileSlice slice;
	bool is_streamed = false;
	int sample_rate = 44100;
	uint64_t total_frames = 0;

	{
		std::lock_guard<std::mutex> lock(mu_);
		auto it = sounds_.find(id);
		if (it == sounds_.end() || !it->second) return false;
		auto& s = *it->second;
		is_streamed = s.is_streamed;
		if (!is_streamed) {
			if (!s.pcm && !s.vorbis) return false;
			s.loop = loop;
			s.volume = std::max(0.0f, std::min(2.0f, volume));
			s.pitch = std::max(0.25f, std::min(4.0f, pitch));
			s.pan = std::max(-1.0f, std::min(1.0f, pan));
			s.frac_pos = 0.0;
			s.tail_frames = 0;
			s.last_used_seq = seq_++;
			uint64_t target = (offset_sec > 0.01f)
				? static_cast<uint64_t>(offset_sec * s.sample_rate)
				: 0;
			if (s.pcm) {
				// Seeking is just a read cursor; clamp so a bad offset cannot run off the buffer.
				const uint64_t total = s.pcm->size() / 2;
				s.played_frames = (target < total) ? target : 0;
			} else if (target > 0) {
				stb_vorbis_seek(s.vorbis, static_cast<unsigned int>(target));
				s.played_frames = target;
			} else {
				stb_vorbis_seek_start(s.vorbis);
				s.played_frames = 0;
			}
			s.playing = true;
			return true;
		}
		// Pause consumer while we seek & prefill outside mu_
		s.playing = false;
		st = s.stream;
		slice = s.stream_slice;
		sample_rate = s.sample_rate;
		total_frames = s.total_frames;
	}

	// Reopen stream outside mu_ if it was closed on stop()
	if (!st || st->closed.load(std::memory_order_acquire) || !st->vorbis) {
		auto fresh = std::make_shared<StreamState>();
		int ch = 2;
		int sr = 44100;
		uint64_t tf = 0;
		int err = 0;
		if (!open_stream_state(slice, *fresh, ch, sr, tf, err)) {
			platform::log_error("AudioEngine::play reopen stream failed (%d)", err);
			return false;
		}
		st = std::move(fresh);
		sample_rate = sr;
		total_frames = tf;
	}

	uint64_t start_frames = 0;
	{
		std::lock_guard<std::mutex> dec_lk(st->dec_mu);
		if (!st->vorbis) return false;
		st->active.store(false, std::memory_order_relaxed);
		st->closed.store(false, std::memory_order_relaxed);
		st->loop.store(loop, std::memory_order_relaxed);
		st->eof.store(false, std::memory_order_relaxed);
		st->read_pos.store(0, std::memory_order_relaxed);
		st->write_pos.store(0, std::memory_order_relaxed);
		if (offset_sec > 0.01f) {
			uint64_t target = static_cast<uint64_t>(offset_sec * sample_rate);
			if (loop && total_frames > 0) {
				target %= total_frames;
			}
			if (target > 0 && stb_vorbis_seek(st->vorbis, static_cast<unsigned int>(target))) {
				start_frames = target;
			} else {
				stb_vorbis_seek_start(st->vorbis);
				start_frames = 0;
			}
		} else {
			stb_vorbis_seek_start(st->vorbis);
			start_frames = 0;
		}
		// Pre-fill ~370 ms (16384 frames = half the ring) synchronously so playback rides
		// through post-battle Scene_Map ImageLoader + GC bursts without underrunning.
		constexpr size_t kPrefillChunk = 2048;
		int16_t prefill_tmp[kPrefillChunk * 2];
		st->decode_into_ring_locked(16384, prefill_tmp, kPrefillChunk);
		st->active.store(true, std::memory_order_release);
	}

	{
		std::lock_guard<std::mutex> lock(mu_);
		auto it = sounds_.find(id);
		if (it == sounds_.end() || !it->second) {
			st->close();
			return false;
		}
		auto& s = *it->second;
		s.stream = st;
		s.sample_rate = sample_rate;
		s.total_frames = total_frames;
		s.loop = loop;
		s.volume = std::max(0.0f, std::min(2.0f, volume));
		s.pitch = std::max(0.25f, std::min(4.0f, pitch));
		s.pan = std::max(-1.0f, std::min(1.0f, pan));
		s.frac_pos = 0.0;
		s.tail_frames = 0;
		s.played_frames = start_frames;
		s.last_used_seq = seq_++;
		s.playing = true;
	}
	stream_wake_.store(true, std::memory_order_release);
	stream_cv_.notify_one();
	return true;
}

void AudioEngine::stop(int id) {
	if (headless_) return;
	std::vector<std::shared_ptr<StreamState>> deferred_close;
	{
		std::lock_guard<std::mutex> lock(mu_);
		auto it = sounds_.find(id);
		if (it != sounds_.end() && it->second) {
			it->second->playing = false;
			it->second->last_used_seq = seq_++;
			if (it->second->is_streamed) {
				// Immediately release FILE*, stb_vorbis decoder state, stdio buffer, and PCM ring.
				// Keep the tiny Sound shell (stream_slice) so replay works if needed.
				close_sound(*it->second, deferred_close);
			}
#ifdef PLATFORM_VITA
			if (it->second->ogg_data && it->second->ogg_data.use_count() == 1 &&
				it->second->ogg_data->size() > kSeCacheMaxFileBytes) {
				close_sound(*it->second, deferred_close);
				sounds_.erase(it);
			}
#endif
		}
	}
	for (auto& st : deferred_close) {
		if (st) st->close();
	}
}

void AudioEngine::update(int id, float volume, float pitch, float pan) {
	if (headless_) return;
	std::lock_guard<std::mutex> lock(mu_);
	auto it = sounds_.find(id);
	if (it == sounds_.end() || !it->second) return;
	it->second->volume = std::max(0.0f, std::min(2.0f, volume));
	it->second->pitch = std::max(0.25f, std::min(4.0f, pitch));
	it->second->pan = std::max(-1.0f, std::min(1.0f, pan));
}

void AudioEngine::unload(int id) {
	if (headless_) return;
	std::vector<std::shared_ptr<StreamState>> deferred_close;
	{
		std::lock_guard<std::mutex> lock(mu_);
		auto it = sounds_.find(id);
		if (it != sounds_.end()) {
			if (it->second) close_sound(*it->second, deferred_close);
			sounds_.erase(it);
		}
	}
	for (auto& st : deferred_close) {
		if (st) st->close();
	}
}

bool AudioEngine::is_playing(int id) {
	if (headless_) return false;
	std::lock_guard<std::mutex> lock(mu_);
	auto it = sounds_.find(id);
	return (it != sounds_.end() && it->second && it->second->playing);
}

float AudioEngine::get_position(int id) {
	if (headless_) return 0.0f;
	std::lock_guard<std::mutex> lock(mu_);
	auto it = sounds_.find(id);
	if (it == sounds_.end() || !it->second || it->second->sample_rate <= 0) return 0.0f;
	return static_cast<float>(it->second->played_frames) / static_cast<float>(it->second->sample_rate);
}

size_t AudioEngine::memory_bytes() const {
	std::lock_guard<std::mutex> lock(mu_);
	std::unordered_set<const void*> seen;
	size_t total = 0;
	for (const auto& kv : se_cache_) {
		if (kv.second.data && seen.insert(kv.second.data.get()).second) {
			total += kv.second.data->size();
		}
	}
	for (const auto& kv : pcm_cache_) {
		if (kv.second.pcm && seen.insert(kv.second.pcm.get()).second) {
			total += kv.second.pcm->size() * sizeof(int16_t);
		}
	}
	for (const auto& kv : sounds_) {
		if (!kv.second) continue;
		if (kv.second->ogg_data && seen.insert(kv.second->ogg_data.get()).second) {
			total += kv.second->ogg_data->size();
		}
		if (kv.second->pcm && seen.insert(kv.second->pcm.get()).second) {
			total += kv.second->pcm->size() * sizeof(int16_t);
		}
		if (kv.second->stream) {
			total += kv.second->stream->io_buf_size;
			total += kv.second->stream->ring_cap * 2 * sizeof(int16_t);
		}
	}
	return total;
}

void AudioEngine::sdl_callback(void* userdata, uint8_t* stream, int len) {
	auto* self = static_cast<AudioEngine*>(userdata);
	std::memset(stream, 0, static_cast<size_t>(len));
	self->mix(reinterpret_cast<int16_t*>(stream), len / 4);
}

void AudioEngine::mix(int16_t* out, int frames) {
	bool wake_streamer = false;
	{
		std::lock_guard<std::mutex> lock(mu_);
		if (static_cast<int>(acc_.size()) < frames * 2) {
			acc_.resize(static_cast<size_t>(frames) * 2);
		}
		std::fill(acc_.begin(), acc_.begin() + frames * 2, 0.0f);

		for (auto& kv : sounds_) {
			if (!kv.second) continue;
			auto& s = *kv.second;
			if (!s.playing) continue;
			if (s.is_streamed) {
				if (!s.stream) continue;
			} else if (!s.pcm) {
				if (!s.vorbis) continue;
			}

			double rate_ratio = (static_cast<double>(s.sample_rate) / static_cast<double>(out_freq_)) *
								static_cast<double>(s.pitch);
			if (rate_ratio < 0.1) rate_ratio = 0.1;
			if (rate_ratio > 4.0) rate_ratio = 4.0;

			float gain_l = s.volume * std::min(1.0f, 1.0f - s.pan) * (1.0f / 32768.0f);
			float gain_r = s.volume * std::min(1.0f, 1.0f + s.pan) * (1.0f / 32768.0f);

			auto decode_frames = [&](int16_t* dst, int want_frames) -> int {
				if (s.is_streamed) {
					bool reached_eof = false;
					int got = s.stream->read_pcm(dst, want_frames, reached_eof);
					s.played_frames += static_cast<uint64_t>(got);
					if (s.loop && s.total_frames > 0 && s.played_frames >= s.total_frames) {
						s.played_frames %= s.total_frames;
					}
					if (got == 0 && reached_eof) {
						s.playing = false;
						s.stream->active.store(false, std::memory_order_relaxed);
					} else if (s.stream->buffered_frames() < (s.stream->ring_cap * 3) / 4) {
						wake_streamer = true;
					}
					return got;
				}
				if (s.pcm) {
					// Already-decoded stereo PCM: played_frames is just a read cursor.
					const std::vector<int16_t>& buf = *s.pcm;
					const uint64_t total = buf.size() / 2;
					int done = 0;
					while (done < want_frames) {
						if (s.played_frames >= total) {
							if (s.loop && total > 0) {
								s.played_frames = 0;
							} else {
								s.playing = false;
								break;
							}
						}
						const uint64_t avail = total - s.played_frames;
						const uint64_t want = static_cast<uint64_t>(want_frames - done);
						const int take = static_cast<int>(avail < want ? avail : want);
						std::memcpy(dst + static_cast<size_t>(done) * 2,
						            buf.data() + static_cast<size_t>(s.played_frames) * 2,
						            static_cast<size_t>(take) * 2 * sizeof(int16_t));
						done += take;
						s.played_frames += static_cast<uint64_t>(take);
					}
					return done;
				}
				int decoded_total = 0;
				while (decoded_total < want_frames) {
					int want = want_frames - decoded_total;
					int got = stb_vorbis_get_samples_short_interleaved(
						s.vorbis, 2, dst + decoded_total * 2, want * 2);
					if (got <= 0) {
						if (s.loop) {
							stb_vorbis_seek_start(s.vorbis);
							s.played_frames = 0;
							got = stb_vorbis_get_samples_short_interleaved(
								s.vorbis, 2, dst + decoded_total * 2, want * 2);
							if (got <= 0) {
								s.playing = false;
								break;
							}
						} else {
							s.playing = false;
							break;
						}
					}
					decoded_total += got;
					s.played_frames += static_cast<uint64_t>(got);
				}
				return decoded_total;
			};

			if (std::fabs(rate_ratio - 1.0) < 0.002) {
				// Fast 1:1 path (normal 44.1 kHz BGM / SE with pitch = 1.0)
				if (static_cast<int>(scratch_.size()) < frames * 2) {
					scratch_.resize(static_cast<size_t>(frames) * 2);
				}
				int decoded_total = 0;
				if (s.tail_frames > 0) {
					int take = std::min(s.tail_frames, frames);
					std::memcpy(scratch_.data(), s.tail, static_cast<size_t>(take) * 2 * sizeof(int16_t));
					decoded_total = take;
					int rem = s.tail_frames - take;
					if (rem > 0) {
						std::memmove(s.tail, s.tail + take * 2, static_cast<size_t>(rem) * 2 * sizeof(int16_t));
					}
					s.tail_frames = rem;
				}
				if (decoded_total < frames) {
					decoded_total += decode_frames(scratch_.data() + decoded_total * 2, frames - decoded_total);
				}
				for (int i = 0; i < decoded_total; ++i) {
					acc_[i * 2 + 0] += static_cast<float>(scratch_[i * 2 + 0]) * gain_l;
					acc_[i * 2 + 1] += static_cast<float>(scratch_[i * 2 + 1]) * gain_r;
				}
				s.frac_pos = 0.0;
			} else {
				// Sample-accurate linear-interpolated resampler for non-44.1 kHz OGGs and pitch != 1.0
				double end_pos = s.frac_pos + static_cast<double>(frames) * rate_ratio;
				int need_total = static_cast<int>(std::floor(end_pos)) + 2;
				if (static_cast<int>(scratch_.size()) < need_total * 2) {
					scratch_.resize(static_cast<size_t>(need_total) * 2);
				}

				int base_offset = s.tail_frames;
				if (base_offset > 0) {
					std::memcpy(scratch_.data(), s.tail, static_cast<size_t>(base_offset) * 2 * sizeof(int16_t));
				}
				int need_new = std::max(0, need_total - base_offset);
				int decoded = (need_new > 0) ? decode_frames(scratch_.data() + base_offset * 2, need_new) : 0;
				int avail = base_offset + decoded;
				if (avail <= 0) {
					s.tail_frames = 0;
					continue;
				}

				double pos = s.frac_pos;
				for (int i = 0; i < frames; ++i) {
					int idx = static_cast<int>(pos);
					if (idx >= avail) break;
					int idx1 = (idx + 1 < avail) ? (idx + 1) : (avail - 1);
					float frac = static_cast<float>(pos - static_cast<double>(idx));
					float l = static_cast<float>(scratch_[idx * 2 + 0]) * (1.0f - frac) +
							  static_cast<float>(scratch_[idx1 * 2 + 0]) * frac;
					float r = static_cast<float>(scratch_[idx * 2 + 1]) * (1.0f - frac) +
							  static_cast<float>(scratch_[idx1 * 2 + 1]) * frac;
					acc_[i * 2 + 0] += l * gain_l;
					acc_[i * 2 + 1] += r * gain_r;
					pos += rate_ratio;
				}

				int consumed = static_cast<int>(std::floor(pos));
				if (consumed >= avail) {
					s.tail_frames = 0;
					s.frac_pos = 0.0;
				} else {
					int rem = std::min(avail - consumed, 4);
					std::memcpy(s.tail, scratch_.data() + consumed * 2, static_cast<size_t>(rem) * 2 * sizeof(int16_t));
					s.tail_frames = rem;
					s.frac_pos = pos - static_cast<double>(consumed);
				}
			}
		}

		for (int i = 0; i < frames * 2; ++i) {
			float v = std::max(-1.0f, std::min(1.0f, acc_[i]));
			out[i] = static_cast<int16_t>(v * 32767.0f);
		}
	}

	if (wake_streamer) {
		stream_wake_.store(true, std::memory_order_release);
		stream_cv_.notify_one();
	}
}
