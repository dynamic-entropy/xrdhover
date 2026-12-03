#ifndef XRDHOVER_SOFT_FAULT_LOG_HH
#define XRDHOVER_SOFT_FAULT_LOG_HH

#include "xrdhover/metrics.hh"

#include <XrdCl/XrdClLog.hh>

#include <string>

namespace xrdhover {

// Classify an XrdCl Error log line into a coarse soft-fault kind.
std::string ClassifySoftFaultMessage(const std::string& message);

// True if the formatted line is an XrdCl Error whose topic is not App.
// App is xrdhover's own topic (see log.hh) and is not a soft fault.
bool IsXrdClErrorLogLine(const std::string& message);

// Tee XrdCl log output to stderr and count non-App Error lines as soft faults.
// Does not own the MetricsRegistry; caller must TearDown before registry dies.
class SoftFaultLogOut final : public XrdCl::LogOut {
public:
    explicit SoftFaultLogOut(MetricsRegistry* registry);
    void Write(const std::string& message) override;

    // Install as XrdCl log output (replaces previous). Call TearDown to restore cerr.
    static void Install(MetricsRegistry* registry);
    static void TearDown();

private:
    MetricsRegistry* registry_;
};

}  // namespace xrdhover

#endif  // XRDHOVER_SOFT_FAULT_LOG_HH
