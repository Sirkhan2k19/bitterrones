// Step 8: a minimal HTTP GET on top of libcurl.

#include "tracker/http_client.hpp"

#include <memory>
#include <string>

#include <curl/curl.h>

#include "common/types.hpp"

namespace bt {

namespace {

// Tracker replies are small
constexpr std::size_t kMaxBodySize = 4 * 1024 * 1024;

void ensure_curl_initialised() {
    struct CurlGlobal {
        CurlGlobal() {
            if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
                throw TrackerError("libcurl: global initialisation failed");
            }
        }
        ~CurlGlobal() { curl_global_cleanup(); }
    };
    static const CurlGlobal global;
}

// libcurl calls this for each chunk of the body it receives. 
std::size_t collect_body(char* data, std::size_t size, std::size_t count, void* user) {
    auto* body = static_cast<std::string*>(user);
    const std::size_t bytes = size * count;
    if (body->size() + bytes > kMaxBodySize) {
        return 0;
    }
    body->append(data, bytes);
    return bytes;
}

// setopt is reported instead of ignored.
template <typename T>
void set(CURL* curl, CURLoption option, T value) {
    if (curl_easy_setopt(curl, option, value) != CURLE_OK) {
        throw TrackerError("libcurl: could not set an option");
    }
}

}

std::string http_get(const std::string& url) {
    ensure_curl_initialised();

    const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), &curl_easy_cleanup);
    if (!handle) {
        throw TrackerError("libcurl: could not create a handle");
    }
    CURL* curl = handle.get();

    std::string body;
    char error[CURL_ERROR_SIZE] = {};

    set(curl, CURLOPT_URL, url.c_str());
    set(curl, CURLOPT_HTTPGET, 1L);
    set(curl, CURLOPT_FOLLOWLOCATION, 1L);         // follow redirects
    set(curl, CURLOPT_MAXREDIRS, 3L);              // Max redirects
#if LIBCURL_VERSION_NUM >= 0x075500                
    set(curl, CURLOPT_PROTOCOLS_STR, "http,https");
    set(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
    set(curl, CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTP | CURLPROTO_HTTPS));
    set(curl, CURLOPT_REDIR_PROTOCOLS, static_cast<long>(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
    set(curl, CURLOPT_CONNECTTIMEOUT, 10L);        // seconds to connect
    set(curl, CURLOPT_TIMEOUT, 30L);               // seconds for the whole request
    set(curl, CURLOPT_NOSIGNAL, 1L);               
    set(curl, CURLOPT_ACCEPT_ENCODING, "");       
    set(curl, CURLOPT_USERAGENT, "bt-client/0.1");
    set(curl, CURLOPT_WRITEFUNCTION, &collect_body);
    set(curl, CURLOPT_WRITEDATA, static_cast<void*>(&body));
    set(curl, CURLOPT_ERRORBUFFER, error);

    const CURLcode result = curl_easy_perform(curl);
    if (result != CURLE_OK) {
        const std::string reason = error[0] != '\0' ? error : curl_easy_strerror(result);
        throw TrackerError("HTTP request failed: " + reason);
    }

    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    if (status != 200) {
        throw TrackerError("tracker answered with HTTP status " + std::to_string(status));
    }
    return body;
}

}
