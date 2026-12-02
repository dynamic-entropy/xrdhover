#ifndef XRDHOVER_RANDOM_IO_HH
#define XRDHOVER_RANDOM_IO_HH

#include <cstdint>
#include <random>

namespace xrdhover {

// Uniform random file offset for a read of `len` bytes.
// Returns 0 when the file cannot hold a full `len` window.
inline uint64_t SampleRandomReadOffset(std::mt19937_64& rng, uint64_t file_size, uint64_t len) {
    if (file_size == 0 || len == 0 || len >= file_size) {
        return 0;
    }
    return std::uniform_int_distribution<uint64_t>(0, file_size - len)(rng);
}

// One open, one jump. `window` is max_session_bytes.
// A file shorter than the window (or a 0 window) is byte 0 through EOF.
struct SessionWindow {
    uint64_t offset = 0;
    uint64_t bytes = 0;
};

inline SessionWindow PlanSessionWindow(std::mt19937_64& rng, uint64_t file_size, uint64_t window) {
    SessionWindow w;
    if (file_size == 0) return w;
    if (window == 0 || window >= file_size) {
        w.bytes = file_size;
        return w;
    }
    w.offset = SampleRandomReadOffset(rng, file_size, window);
    w.bytes = window;
    return w;
}

}  // namespace xrdhover

#endif  // XRDHOVER_RANDOM_IO_HH
