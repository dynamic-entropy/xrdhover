#pragma once

#include <optional>
#include <string>

namespace xrdhover {

// Empty optional on any failure, including a timeout of 5 seconds.
std::optional<std::string> FetchRateBody(const std::string& url);

}  // namespace xrdhover
