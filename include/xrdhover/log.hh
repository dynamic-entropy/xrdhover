#ifndef XRDHOVER_LOG_HH
#define XRDHOVER_LOG_HH

#include <XrdCl/XrdClConstants.hh>
#include <XrdCl/XrdClDefaultEnv.hh>
#include <XrdCl/XrdClLog.hh>

namespace xrdhover {

// XrdCl leaves the level at NoMsg when XRD_LOGLEVEL is unset or empty, which
// drops Error lines and therefore soft-fault counts. Use Error in that case.
// Any other XRD_LOGLEVEL is left alone.
void InitLogging();

}  // namespace xrdhover

// xrdhover lines use the App topic so SoftFaultLogOut can tell them from
// XrdCl's own Error lines. Level filtering is XrdCl's: Error shows at the
// default level, Warning and Info need a higher XRD_LOGLEVEL.
#define XRDHOVER_LOG_ERR(...) ::XrdCl::DefaultEnv::GetLog()->Error(::XrdCl::AppMsg, __VA_ARGS__)
#define XRDHOVER_LOG_WARN(...) ::XrdCl::DefaultEnv::GetLog()->Warning(::XrdCl::AppMsg, __VA_ARGS__)
#define XRDHOVER_LOG_INFO(...) ::XrdCl::DefaultEnv::GetLog()->Info(::XrdCl::AppMsg, __VA_ARGS__)

#endif  // XRDHOVER_LOG_HH
