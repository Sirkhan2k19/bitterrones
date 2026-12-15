#pragma once
// Minimal HTTP client on top of libcurl, used by announce().

#include <string>

namespace bt {

// Sends an HTTP GET and returns the response body as raw bytes (binary-safe).
// Follows up to 3 redirects, gives up after 10 s to connect or 30 s in total, and refuses
// bodies over 4 MiB. Only http:// and https:// are allowed.
std::string http_get(const std::string& url);

}  