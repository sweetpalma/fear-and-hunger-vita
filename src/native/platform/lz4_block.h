#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace platform {

// Minimal, zero-dependency LZ4 raw block decompressor (~200-350 MB/s on Vita ARMv7).
// Used for both MVT2/MVTX textures (canvas2d.cpp) and MVZ4-compressed PAK entries (platform.cpp).
inline bool lz4_decompress_block(const uint8_t* src, size_t src_size, uint8_t* dst, size_t dst_size) {
	size_t ip = 0;
	size_t op = 0;
	while (ip < src_size) {
		uint8_t tok = src[ip++];
		size_t lit_len = tok >> 4;
		if (lit_len == 15) {
			uint8_t s;
			do {
				if (ip >= src_size) return false;
				s = src[ip++];
				lit_len += s;
			} while (s == 255);
		}
		if (ip + lit_len > src_size || op + lit_len > dst_size) return false;
		if (lit_len > 0) {
			std::memcpy(dst + op, src + ip, lit_len);
			ip += lit_len;
			op += lit_len;
		}
		if (ip >= src_size) break; // End of LZ4 block

		if (ip + 2 > src_size) return false;
		size_t offset = static_cast<size_t>(src[ip]) | (static_cast<size_t>(src[ip + 1]) << 8);
		ip += 2;
		if (offset == 0 || offset > op) return false;

		size_t match_len = (tok & 0x0F) + 4;
		if ((tok & 0x0F) == 15) {
			uint8_t s;
			do {
				if (ip >= src_size) return false;
				s = src[ip++];
				match_len += s;
			} while (s == 255);
		}
		if (op + match_len > dst_size) return false;

		size_t match_pos = op - offset;
		if (offset >= match_len) {
			std::memcpy(dst + op, dst + match_pos, match_len);
			op += match_len;
		} else {
			// Overlapping match (RLE-like pattern)
			for (size_t i = 0; i < match_len; ++i) {
				dst[op + i] = dst[match_pos + i];
			}
			op += match_len;
		}
	}
	return op == dst_size;
}

} // namespace platform
