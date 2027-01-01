#include "xrdhover/scheduler.hh"

#include <algorithm>
#include <utility>

namespace xrdhover {

Scheduler::Scheduler(const RunConfig& cfg)
    : cfg_(cfg), rng_(cfg.seed), offset_rng_(cfg.seed) {}

const WorkItem& Scheduler::Peek() {
    if (!peeked_) peeked_ = Make();
    return *peeked_;
}

WorkItem Scheduler::Next() {
    Peek();
    return *std::exchange(peeked_, std::nullopt);
}

WorkItem Scheduler::Make() {
    WorkItem item;
    // files.txt in order, wrapping. The seed is not a file sampler.
    const size_t idx = next_file_ % cfg_.files.size();
    ++next_file_;
    const std::string& path = cfg_.files[idx];

    item.session.url = JoinUrl(cfg_.endpoint, path, cfg_.scitag);
    item.session.chunk_size = cfg_.chunk_size;
    item.session.max_bytes = cfg_.max_bytes;
    item.session.offset = 0;
    item.session.random_offset = false;
    // One draw per open. The session uses this seed for a single window start.
    item.session.offset_seed = offset_rng_();
    item.session.wall_timeout_s = cfg_.session_timeout_s;

    bool use_vector = false;
    switch (cfg_.pattern) {
        case PatternType::Sequential:
            break;
        case PatternType::Random:
            item.session.random_offset = true;
            break;
        case PatternType::Vector:
            use_vector = true;
            break;
        case PatternType::Mixed: {
            item.session.random_offset =
                std::uniform_real_distribution<double>(0.0, 1.0)(rng_) < 0.5;
            use_vector = std::uniform_real_distribution<double>(0.0, 1.0)(rng_) < cfg_.vector_fraction;
            break;
        }
    }

    if (use_vector) {
        item.session.vector_chunks = std::max<uint16_t>(1, cfg_.vector_chunks);
    }

    item.op_bytes = ComputeOpBytes(cfg_, use_vector);
    return item;
}

}  // namespace xrdhover
