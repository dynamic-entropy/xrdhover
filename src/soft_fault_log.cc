#include "xrdhover/soft_fault_log.hh"

#include <XrdCl/XrdClDefaultEnv.hh>

#include <cstdio>
#include <mutex>

namespace xrdhover {
namespace {

std::mutex g_stderr_mu;

// XrdCl names the AppMsg topic "App" and space-pads it. The topic bracket
// is the field immediately after the level: "[<time>][<level>][<topic>] ..."
// or, without a timestamp, "[<level>][<topic>] ...".
bool IsAppTopic(const std::string& message) {
    size_t i = 0;
    while (i < message.size()) {
        const auto open = message.find('[', i);
        if (open == std::string::npos) return false;
        const auto close = message.find(']', open + 1);
        if (close == std::string::npos) return false;
        std::string field = message.substr(open + 1, close - open - 1);
        while (!field.empty() && field.back() == ' ') field.pop_back();
        const bool level = field == "Error" || field == "Warning" || field == "Info" ||
                           field == "Debug" || field == "Dump";
        if (level) {
            const auto topic = message.find('[', close + 1);
            if (topic == std::string::npos || topic + 4 >= message.size()) return false;
            if (message.compare(topic + 1, 3, "App") != 0) return false;
            const char next = message[topic + 4];
            return next == ' ' || next == ']';
        }
        i = close + 1;
    }
    return false;
}

}  // namespace

std::string ClassifySoftFaultMessage(const std::string& message) {
    auto has = [&](const char* s) { return message.find(s) != std::string::npos; };

    if (has("timeout") || has("Timeout") || has("TIMEDOUT") || has("etimedout")) return "timeout";
    if (has("redirect") || has("Redirect")) return "redirect";
    if (has("TLS") || has("certificate") || has("Certificate") || has("handshake") ||
        has("authentication") || has("Unauthorized"))
        return "tls_auth";
    if (has("connection reset") || has("Connection refused") || has("Unable to connect") ||
        has("Socket error") || has("Broken pipe") || has("Network is unreachable") ||
        has("No route to host"))
        return "connection";
    if (has("Unable to get the response") || has("kXR_read") || has("kXR_readv") || has("kXR_open"))
        return "io";
    return "other";
}

bool IsXrdClErrorLogLine(const std::string& message) {
    // XrdCl format: ...[Error  ][Topic ...] ...
    // App is xrdhover's own topic and must not inflate soft-fault counts.
    return message.find("[Error") != std::string::npos && !IsAppTopic(message);
}

SoftFaultLogOut::SoftFaultLogOut(MetricsRegistry* registry) : registry_(registry) {}

void SoftFaultLogOut::Write(const std::string& message) {
    {
        std::lock_guard<std::mutex> lock(g_stderr_mu);
        std::fputs(message.c_str(), stderr);
        if (!message.empty() && message.back() != '\n') std::fputc('\n', stderr);
    }
    if (registry_ && IsXrdClErrorLogLine(message)) {
        registry_->ObserveSoftFault(ClassifySoftFaultMessage(message));
    }
}

void SoftFaultLogOut::Install(MetricsRegistry* registry) {
    XrdCl::DefaultEnv::GetLog()->SetOutput(new SoftFaultLogOut(registry));
}

void SoftFaultLogOut::TearDown() {
    XrdCl::DefaultEnv::GetLog()->SetOutput(new XrdCl::LogOutCerr());
}

}  // namespace xrdhover
