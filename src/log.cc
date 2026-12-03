#include "xrdhover/log.hh"

#include <cstdlib>

namespace xrdhover {

void InitLogging() {
    const char* level = std::getenv("XRD_LOGLEVEL");
    if (level == nullptr || level[0] == '\0') {
        XrdCl::DefaultEnv::SetLogLevel("Error");
    }
}

}  // namespace xrdhover
