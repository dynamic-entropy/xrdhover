#ifndef XRDHOVER_PROM_ENCODE_HH
#define XRDHOVER_PROM_ENCODE_HH

#include "xrdhover/metrics.hh"

#include <string>

namespace xrdhover {

// Encode a MetricsSnapshot as Prometheus text exposition (0.0.4).
//
// The live view is a *link* (src_dst = SOURCE__DEST):
//   Layer 1 — link: bytes, sessions, achieved/target rate, inflight,
//             max_inflight, errors, open/ttfb/read-op means.
//             ClassAds carry the scalars, including CPU and wall.
//   Layer 2 — cms_site attribution: site_sessions, site_achieved_rate.
//             Unmapped disks use cms_site="unmapped".
// Disk nodes stay on MetricsSnapshot::by_data_server for the site rollup
// and result.json. They are not Prometheus series.
//
// Common labels: src_dst (workload run_id / SOURCE__DEST), job_id, host
// (worker gethostname), target, endpoint, source, dest.
// job_id is unique per Condor job so N jobs on one link stay distinct
// samples. Grafana sums it away; it is not a dashboard dimension.
// Open, TTFB, and read-op stay type histogram: one le="+Inf" bucket, _sum,
// and _count. The mean is rate(_sum)/rate(_count). Finite bounds and
// percentiles stay in result.json and are not scraped.
// Every metric name is prefixed with xrdhover_ (Prometheus application namespace).
std::string EncodePrometheusText(const MetricsSnapshot& snap);

}  // namespace xrdhover

#endif  // XRDHOVER_PROM_ENCODE_HH
