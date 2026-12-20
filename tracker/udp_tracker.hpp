// UDP tracker announces (BEP 15): a connect exchange that gets a connection
// id, then an announce exchange that uses it.
#pragma once

#include <string>

#include "runtime/task.hpp"
#include "tracker/tracker.hpp"

namespace bt {

// True for udp://host:port URLs.
bool is_udp_url(const std::string& url);

// Announces to request.announce_url, a udp:// URL. Resends lost packets a
// few times. Throws TrackerError if the tracker never answers or refuses.
rt::task<announce_response2> udp_announce(announce_request request);

} // namespace bt
