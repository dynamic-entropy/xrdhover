#include "xrdhover/run_config.hh"

#include <XrdCl/XrdClURL.hh>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <stdexcept>

namespace xrdhover {

const char* PatternTypeName(PatternType t) {
    switch (t) {
        case PatternType::Sequential:
            return "sequential";
        case PatternType::Random:
            return "random";
        case PatternType::Vector:
            return "vector";
        case PatternType::Mixed:
            return "mixed";
    }
    return "unknown";
}

uint64_t ComputeOpBytes(const RunConfig& cfg, bool use_vector) {
    const uint64_t chunk = std::max<uint64_t>(cfg.chunk_size, 1);
    if (use_vector) {
        return chunk * std::max<uint16_t>(1, cfg.vector_chunks);
    }
    return chunk;
}

uint64_t ComputeBucketCapacity(const RunConfig& cfg) {
    if (cfg.target_rate_bytes_per_s == 0) return 0;
    if (cfg.target_rate_bytes_per_s > UINT64_MAX / kBucketCapacitySec) return UINT64_MAX;
    return cfg.target_rate_bytes_per_s * kBucketCapacitySec;
}

uint64_t ComputeBucketRefill(const RunConfig& cfg) {
    // 102% of target_rate. The gauge still reports target_rate_bytes_per_s.
    constexpr uint64_t kRefillPercent = 102;
    const uint64_t rate = cfg.target_rate_bytes_per_s;
    if (rate == 0) return 0;
    if (rate > UINT64_MAX / kRefillPercent) return UINT64_MAX;
    return (rate * kRefillPercent + 50) / 100;
}

uint64_t ComputeBucketInitial(const RunConfig& cfg) {
    if (cfg.target_rate_bytes_per_s == 0) return 0;
    const bool may_vector =
        cfg.pattern == PatternType::Vector || cfg.pattern == PatternType::Mixed;
    return ComputeOpBytes(cfg, may_vector);
}

void ResolveRunConfig(RunConfig& cfg) {
    if (cfg.target_rate_bytes_per_s == 0) return;
    const bool may_vector =
        cfg.pattern == PatternType::Vector || cfg.pattern == PatternType::Mixed;
    const uint64_t charge = ComputeOpBytes(cfg, may_vector);
    const uint64_t capacity = ComputeBucketCapacity(cfg);
    if (charge > capacity) {
        throw std::runtime_error(
            "one Read is larger than twenty seconds of target_rate; "
            "lower the read size or raise the rate");
    }
}

std::string JoinUrl(const std::string& endpoint, const std::string& path, int scitag) {
    std::string url;
    if (path.empty()) {
        url = endpoint;
    } else if (path.compare(0, 7, "root://") == 0) {
        // Absolute root:// URL in the filelist — use as-is.
        url = path;
    } else if (endpoint.empty()) {
        url = path;
    } else {
        url = endpoint;
        // Ensure exactly one trailing slash on the authority so an absolute path
        // ("/lfs/...") becomes root://host:port//lfs/... (XRootD absolute form).
        if (url.back() != '/') url.push_back('/');
        url += path;
    }
    if (scitag < 65 || scitag > 65535) return url;

    XrdCl::URL parsed(url);
    if (!parsed.IsValid()) return url;
    if (parsed.GetParams().find("scitag.flow") != parsed.GetParams().end()) return url;
    parsed.SetParam("scitag.flow", std::to_string(scitag));
    const std::string tagged = parsed.GetURL();
    return tagged.empty() ? url : tagged;
}

std::vector<std::string> LoadFileList(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open filelist: " + path);

    std::vector<std::string> files;
    std::string line;
    while (std::getline(in, line)) {
        // Trim
        size_t a = 0;
        while (a < line.size() && (line[a] == ' ' || line[a] == '\t' || line[a] == '\r')) ++a;
        size_t b = line.size();
        while (b > a && (line[b - 1] == ' ' || line[b - 1] == '\t' || line[b - 1] == '\r')) --b;
        if (a >= b) continue;
        if (line[a] == '#') continue;
        files.emplace_back(line.substr(a, b - a));
    }
    if (files.empty()) throw std::runtime_error("filelist is empty: " + path);
    return files;
}

}  // namespace xrdhover
