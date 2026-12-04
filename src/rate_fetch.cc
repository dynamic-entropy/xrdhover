#include "xrdhover/rate_fetch.hh"

#include <curl/curl.h>

#include <memory>

namespace xrdhover {
namespace {

size_t AppendBody(char* ptr, size_t size, size_t nmemb, void* userdata) {
    if (nmemb != 0 && size > (static_cast<size_t>(-1) / nmemb)) return 0;
    const size_t n = size * nmemb;
    auto* out = static_cast<std::string*>(userdata);
    out->append(ptr, n);
    return n;
}

}  // namespace

std::optional<std::string> FetchRateBody(const std::string& url) {
    static const CURLcode global = curl_global_init(CURL_GLOBAL_DEFAULT);
    if (global != CURLE_OK) return std::nullopt;

    using CurlHandle = std::unique_ptr<CURL, decltype(&curl_easy_cleanup)>;
    CurlHandle curl(curl_easy_init(), &curl_easy_cleanup);
    if (!curl) return std::nullopt;

    std::string body;
    curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, 5L);
    curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, AppendBody);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &body);

    const CURLcode rc = curl_easy_perform(curl.get());
    if (rc != CURLE_OK) return std::nullopt;

    long status = 0;
    if (curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status) != CURLE_OK) {
        return std::nullopt;
    }
    if (status < 200 || status > 299) return std::nullopt;
    return body;
}

}  // namespace xrdhover
