#ifndef XRDHOVER_PROM_ENCODE_HH
#define XRDHOVER_PROM_ENCODE_HH

#include "xrdhover/metrics.hh"

#include <string>

namespace xrdhover {

// Encode a MetricsSnapshot as Prometheus text exposition (0.0.4).
//
// The live view is a *link* (src_dst = SOURCE__DEST):
//   Layer 1 — link: bytes, sessions, achieved/target rate, inflight,
//             max_inflight, errors, histograms. ClassAds carry these scalars.
//   Layer 2 — cms_site attribution: site_bytes, site_sessions,
//             site_achieved_rate. Unmapped disks use cms_site="unmapped".
//   Layer 3 — data_server fan-out: server_bytes, server_sessions,
//             server_achieved_rate. One root:// gateway opens on many disk
//             nodes; each node is its own series. Summing layer 3 equals
//             layer 1. Do not add these into the ClassAd scalars.
//
// Common labels: src_dst (workload run_id / SOURCE__DEST), job_id, host
// (worker gethostname), target, endpoint, source, dest.
// job_id is unique per Condor job so N jobs on one link stay distinct
// samples. Grafana sums it away; it is not a dashboard dimension.
// Histograms use cumulative _bucket{le="..."} + _sum + _count.
// Every metric name is prefixed with xrdhover_ (Prometheus application namespace).
std::string EncodePrometheusText(const MetricsSnapshot& snap);

}  // namespace xrdhover

#endif  // XRDHOVER_PROM_ENCODE_HH
