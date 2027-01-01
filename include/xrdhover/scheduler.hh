#ifndef XRDHOVER_SCHEDULER_HH
#define XRDHOVER_SCHEDULER_HH

#include "xrdhover/file_session.hh"
#include "xrdhover/run_config.hh"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace xrdhover {

struct WorkItem {
    FileSessionOptions session;
    uint64_t op_bytes = 0;  // tokens to acquire before this session's first Read
};

// Seeded work generator: picks file + session options from RunConfig.
class Scheduler {
   public:
    explicit Scheduler(const RunConfig& cfg);

    // The next item, without moving on. It stays the same until Next() takes it,
    // so a caller that has to wait for tokens does not skip a file.
    const WorkItem& Peek();

    WorkItem Next();

   private:
    WorkItem Make();

    const RunConfig& cfg_;
    std::mt19937_64 rng_;
    std::mt19937_64 offset_rng_;
    size_t next_file_ = 0;
    std::optional<WorkItem> peeked_;
};

}  // namespace xrdhover

#endif  // XRDHOVER_SCHEDULER_HH
