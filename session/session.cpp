// Session: announces, connects to peers, downloads, then seeds until stop().
// Calls into torrent/, tracker/, session/wire.hpp, piece_picker/, storage/ code.

#include "session/session.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <exception>
#include <random>
#include <stdexcept>
#include <vector>

#include "runtime/event_loop.hpp"
#include "runtime/io.hpp"
#include "runtime/log.hpp"
#include "piece_picker/piece_picker.hpp"
#include "session/wire.hpp"
#include "storage/storage.hpp"
#include "torrent/metainfo.hpp"
#include "tracker/tracker.hpp"
#include "tracker/udp_tracker.hpp"

using namespace std::chrono_literals;

namespace bt {

// What the session needs from one tracker reply.
struct announce_response {
    std::chrono::seconds interval{1800};
    std::vector<net::endpoint> peers;
};

// Announces to one tracker and converts its reply for the session.
// udp:// trackers are awaited; HTTP(S) goes through announce2(), which blocks
// the event loop until the tracker answers (libcurl gives up after 30 s).
static rt::task<announce_response> ask_tracker(std::string url, announce_request request) {
    request.announce_url = url;
    announce_response2 reply;
    if (is_udp_url(url)) {
        reply = co_await udp_announce(request);
    } else {
        reply = announce2(request);
    }

    announce_response response;
    response.interval = std::chrono::seconds(reply.interval2);
    for (const PeerInfo& peer : reply.peers2) {
        std::error_code ec;
        std::vector<net::endpoint> found = net::resolve(peer.ip, peer.port, ec);
        if (!ec && !found.empty()) {
            response.peers.push_back(found[0]);
        }
    }
    co_return response;
}

// The highest port tried when listen_port is busy (the classic BitTorrent range).
static const unsigned short LAST_LISTEN_PORT = 6889;

// Waits between rounds of tracker attempts at startup, before giving up.
static const std::chrono::seconds TRACKER_RETRY_WAITS[] = {5s, 15s, 45s};

// Mainline style: 'M', version digits separated by dashes, padded to 8
// characters, then 12 random characters.
static peer_id make_peer_id() {
    const std::string prefix = "M1-0-0--";
    const std::string letters = "0123456789abcdefghijklmnopqrstuvwxyz";

    std::random_device seed;
    std::mt19937 random(seed());
    std::uniform_int_distribution<std::size_t> pick(0, letters.size() - 1);

    peer_id id{};
    for (std::size_t i = 0; i < id.size(); i++) {
        if (i < prefix.size()) {
            id[i] = static_cast<unsigned char>(prefix[i]);
        } else {
            id[i] = static_cast<unsigned char>(letters[pick(random)]);
        }
    }
    return id;
}

static peer_message simple_message(message_type type) {
    peer_message m;
    m.type = type;
    return m;
}

// One connected peer. Shared between its own task and the tasks sending to
// it, so it lives as long as any of them still uses it.
struct peer {
    int id = 0;
    net::socket socket;
    net::endpoint address;
    bitfield pieces;

    bool am_choking = true;       // we don't let them download
    bool am_interested = false;   // we want something they have
    bool peer_choking = true;     // they don't let us download
    bool peer_interested = false;

    std::vector<block_request> requested;  // our requests not answered yet

    std::deque<peer_message> outbox;  // messages waiting to be sent
    bool sending = false;             // a task is writing the outbox now
    bool closed = false;              // stop sending: the connection failed

    unsigned long downloaded = 0;  // piece bytes they sent us
    unsigned long uploaded = 0;    // piece bytes we sent them
    unsigned long downloaded_at_last_choke = 0;
    unsigned long uploaded_at_last_choke = 0;
};

struct session::impl {
    metainfo info;
    session_options options;
    peer_id my_id;
    piece_picker picker;
    storage disk;

    std::vector<std::shared_ptr<peer>> peers;
    std::deque<net::endpoint> addresses_to_try;
    int connection_count = 0;  // connecting or connected, incoming and outgoing
    int next_peer_id = 1;

    net::socket listener;
    unsigned short listening_port = 0;
    std::chrono::seconds announce_interval{1800};
    bool download_finished = false;

    unsigned long downloaded = 0;      // piece bytes received
    unsigned long uploaded = 0;        // piece bytes sent
    unsigned long verified_bytes = 0;  // bytes in pieces that passed the hash check
    unsigned long downloaded_last_second = 0;
    unsigned long uploaded_last_second = 0;
    double download_rate = 0;
    double upload_rate = 0;

    std::atomic<bool> stop_requested{false};

    impl(const metainfo& torrent, session_options opts)
        : info(torrent), options(opts), my_id(make_peer_id()),
          picker(torrent), disk(torrent, opts.download_dir) {}

    rt::task<> run();

    // Tracker
    announce_request make_announce_request(announce_event event) const;
    rt::task<announce_response> announce_with_retries(announce_event event);
    rt::task<> reannounce_forever();
    rt::task<> announce_completed();
    void add_addresses(const std::vector<net::endpoint>& addresses);

    // Connections
    void open_listener();
    rt::task<> accept_forever();
    void start_more_peers();
    rt::task<> run_outgoing_peer(net::endpoint address);
    rt::task<> run_incoming_peer(rt::incoming_connection in);
    rt::task<> talk_to_peer(net::socket socket, net::endpoint address);
    rt::task<> peer_loop(std::shared_ptr<peer> p);
    void remove_peer(const std::shared_ptr<peer>& p);

    // Messages
    rt::task<> handle_message(std::shared_ptr<peer> p, peer_message message);
    rt::task<> handle_piece(std::shared_ptr<peer> p, peer_message message);
    rt::task<> handle_request(std::shared_ptr<peer> p, block_request block);
    rt::task<> finish_piece(unsigned int piece_index);
    void queue_message(const std::shared_ptr<peer>& p, peer_message message);
    rt::task<> send_outbox(std::shared_ptr<peer> p);
    void update_interest(const std::shared_ptr<peer>& p);
    void request_more_blocks(const std::shared_ptr<peer>& p);
    void request_more_from_all_peers();
    void return_requests(const std::shared_ptr<peer>& p);

    // Background loops
    void update_unchoked();
    rt::task<> choke_every_10_seconds();
    rt::task<> measure_rates();
    rt::task<> watch_for_stop();
};

rt::task<> session::impl::run() {
    try {
        open_listener();
        rt::spawn(accept_forever());
        rt::spawn(watch_for_stop());
        rt::spawn(measure_rates());
        rt::spawn(choke_every_10_seconds());

        announce_response first = co_await announce_with_retries(announce_event::started);
        announce_interval = first.interval;
        add_addresses(first.peers);
        start_more_peers();
    } catch (...) {
        // Without a tracker or a port there is nothing to do: end the program.
        rt::current_loop().stop();
        throw;
    }
    co_await reannounce_forever();
}

announce_request session::impl::make_announce_request(announce_event event) const {
    announce_request request;
    request.info_hash = info.info_hash;
    request.my_id = my_id;
    request.port = listening_port;
    request.uploaded = uploaded;
    request.downloaded = downloaded;
    request.left = info.total_length - verified_bytes;
    request.event = event;
    return request;
}

// Tries every tracker URL, then waits and tries again; throws after the last wait.
rt::task<announce_response> session::impl::announce_with_retries(announce_event event) {
    std::vector<std::string> urls;
    urls.push_back(info.announce_url);
    for (const std::string& url : info.backup_trackers) {
        urls.push_back(url);
    }

    std::size_t round = 0;
    while (true) {
        for (const std::string& url : urls) {
            try {
                announce_response response = co_await ask_tracker(url, make_announce_request(event));
                co_return response;
            } catch (const std::exception& e) {
                rt::log(rt::level::warn, "tracker {} failed: {}", url, e.what());
            }
        }
        if (round == std::size(TRACKER_RETRY_WAITS)) {
            throw std::runtime_error("could not reach any tracker");
        }
        co_await rt::sleep_for(TRACKER_RETRY_WAITS[round]);
        round++;
    }
}

rt::task<> session::impl::reannounce_forever() {
    while (true) {
        // Never announce more than once a minute, whatever the tracker says.
        co_await rt::sleep_for(std::max(announce_interval, std::chrono::seconds(60)));
        try {
            announce_response response =
                co_await ask_tracker(info.announce_url, make_announce_request(announce_event::none));
            announce_interval = response.interval;
            add_addresses(response.peers);
            start_more_peers();
        } catch (const std::exception& e) {
            rt::log(rt::level::warn, "re-announce failed: {}", e.what());
        }
    }
}

rt::task<> session::impl::announce_completed() {
    try {
        co_await ask_tracker(info.announce_url, make_announce_request(announce_event::completed));
    } catch (const std::exception& e) {
        rt::log(rt::level::warn, "completed announce failed: {}", e.what());
    }
}

void session::impl::add_addresses(const std::vector<net::endpoint>& addresses) {
    for (const net::endpoint& address : addresses) {
        addresses_to_try.push_back(address);
    }
}

void session::impl::open_listener() {
    unsigned short last = std::max(options.listen_port, LAST_LISTEN_PORT);
    for (unsigned int port = options.listen_port; port <= last; port++) {
        std::error_code ec;
        std::vector<net::endpoint> any =
            net::resolve("0.0.0.0", static_cast<unsigned short>(port), ec);
        if (ec || any.empty()) {
            continue;
        }
        listener = net::listen_tcp(any[0], 16, ec);
        if (!ec) {
            listening_port = static_cast<unsigned short>(port);
            rt::log(rt::level::info, "listening on port {}", listening_port);
            return;
        }
    }
    throw std::runtime_error("no free port to listen on");
}

rt::task<> session::impl::accept_forever() {
    while (true) {
        bool failed = false;
        try {
            rt::incoming_connection in = co_await rt::accept(listener);
            if (connection_count < options.max_peers) {
                connection_count++;
                rt::spawn(run_incoming_peer(std::move(in)));
            }
            // When full, `in` goes out of scope here and the connection closes.
        } catch (const std::exception& e) {
            rt::log(rt::level::warn, "accept failed: {}", e.what());
            failed = true;
        }
        if (failed) {
            // e.g. out of file descriptors: wait a moment rather than spin
            co_await rt::sleep_for(1s);
        }
    }
}

void session::impl::start_more_peers() {
    while (connection_count < options.max_peers && !addresses_to_try.empty()) {
        net::endpoint address = addresses_to_try.front();
        addresses_to_try.pop_front();
        connection_count++;
        rt::spawn(run_outgoing_peer(address));
    }
}

rt::task<> session::impl::run_outgoing_peer(net::endpoint address) {
    try {
        net::socket s = co_await rt::connect(address, options.connect_timeout);
        co_await talk_to_peer(std::move(s), address);
    } catch (const std::exception& e) {
        rt::log(rt::level::debug, "peer {} ended: {}", address.to_string(), e.what());
    }
    connection_count--;
    start_more_peers();
}

rt::task<> session::impl::run_incoming_peer(rt::incoming_connection in) {
    try {
        co_await talk_to_peer(std::move(in.conn), in.peer);
    } catch (const std::exception& e) {
        rt::log(rt::level::debug, "peer {} ended: {}", in.peer.to_string(), e.what());
    }
    connection_count--;
    start_more_peers();
}

rt::task<> session::impl::talk_to_peer(net::socket socket, net::endpoint address) {
    std::shared_ptr<peer> p = std::make_shared<peer>();
    p->id = next_peer_id++;
    p->socket = std::move(socket);
    p->address = address;
    p->pieces = bitfield(picker.piece_count(), false);

    co_await exchange_handshake(p->socket, info.info_hash, my_id, options.connect_timeout);
    peers.push_back(p);

    try {
        co_await peer_loop(p);
    } catch (...) {
        remove_peer(p);
        throw;
    }
    remove_peer(p);
}

rt::task<> session::impl::peer_loop(std::shared_ptr<peer> p) {
    if (picker.pieces_done() > 0) {
        peer_message ours = simple_message(message_type::bitfield);
        ours.pieces = picker.have();
        queue_message(p, ours);
    }

    while (!p->closed) {
        peer_message message =
            co_await read_message(p->socket, picker.piece_count(), options.idle_timeout);
        co_await handle_message(p, std::move(message));
        request_more_blocks(p);
    }
}

// The peer is gone: give its requests back and free its upload slot.
void session::impl::remove_peer(const std::shared_ptr<peer>& p) {
    p->closed = true;
    return_requests(p);
    picker.peer_removed(p->pieces);
    peers.erase(std::remove(peers.begin(), peers.end(), p), peers.end());
    
    if (!p->am_choking) {
        update_unchoked();
    }

    request_more_from_all_peers();
}

rt::task<> session::impl::handle_message(std::shared_ptr<peer> p, peer_message message) {
    unsigned int index = message.block.piece_index;

    switch (message.type) {
        case message_type::choke:
            // A choking peer drops our pending requests, so others may take them.
            p->peer_choking = true;
            return_requests(p);
            request_more_from_all_peers();
            break;
        case message_type::unchoke:
            p->peer_choking = false;
            break;
        case message_type::interested:
            p->peer_interested = true;
            update_unchoked();
            break;
        case message_type::not_interested:
            p->peer_interested = false;
            update_unchoked();
            break;
        case message_type::have:
            if (index < p->pieces.size() && !p->pieces[index]) {
                p->pieces[index] = true;
                picker.peer_has_piece(index);
                update_interest(p);
            }
            break;
        case message_type::bitfield:
            p->pieces = message.pieces;
            p->pieces.resize(picker.piece_count(), false);
            picker.peer_added(p->pieces);
            update_interest(p);
            break;
        case message_type::request:
            co_await handle_request(p, message.block);
            break;
        case message_type::piece:
            co_await handle_piece(p, std::move(message));
            break;
        case message_type::keep_alive:
        case message_type::cancel:  // requests are answered at once, so nothing to cancel
        case message_type::unknown:
            break;
    }
}

rt::task<> session::impl::handle_request(std::shared_ptr<peer> p, block_request block) {
    const unsigned int MAX_BLOCK = 128 * 1024;  // larger requests are refused by convention
    bool allowed = !p->am_choking && block.piece_index < picker.piece_count() &&
                   picker.have()[block.piece_index] && block.length <= MAX_BLOCK;
    if (!allowed) {
        co_return;
    }

    peer_message reply = simple_message(message_type::piece);
    reply.block = block;
    reply.data = co_await disk.read_block(block);

    p->uploaded += reply.data.size();
    uploaded += reply.data.size();
    queue_message(p, std::move(reply));
}

rt::task<> session::impl::handle_piece(std::shared_ptr<peer> p, peer_message message) {
    // Only accept blocks we asked this peer for (late ones after a choke are dropped).
    bool was_requested = false;
    for (std::size_t i = 0; i < p->requested.size(); i++) {
        block_request asked = p->requested[i];
        
        if (asked.piece_index == message.block.piece_index && asked.offset == message.block.offset) {
            p->requested.erase(p->requested.begin() + static_cast<std::ptrdiff_t>(i));
            was_requested = true;
            break;
        }
    }
    
    if (!was_requested) {
        co_return;
    }

    p->downloaded += message.data.size();
    downloaded += message.data.size();

    if (picker.block_received(message.block, message.data)) {
        co_await finish_piece(message.block.piece_index);
    }
}

rt::task<> session::impl::finish_piece(unsigned int piece_index) {
    std::vector<std::byte> data = picker.take_piece(piece_index);
    unsigned long size = data.size();

    bool ok = co_await disk.verify_and_write(piece_index, std::move(data));
    if (!ok) {
        rt::log(rt::level::warn, "piece {} failed its hash check, downloading again", piece_index);
        picker.piece_failed(piece_index);
        request_more_from_all_peers();
        co_return;
    }

    picker.piece_verified(piece_index);
    verified_bytes += size;

    for (const std::shared_ptr<peer>& other : peers) {
        peer_message have = simple_message(message_type::have);
        have.block.piece_index = piece_index;
        queue_message(other, have);
        update_interest(other);  // we may no longer need anything from them
    }

    if (picker.complete() && !download_finished) {
        download_finished = true;
        rt::log(rt::level::info, "download complete, now seeding");
        rt::spawn(announce_completed());
    }
}

// Messages go through a per-peer outbox so only one task writes a socket at
// a time. Whoever finds nobody sending starts a sender task.
void session::impl::queue_message(const std::shared_ptr<peer>& p, peer_message message) {
    if (p->closed) {
        return;
    }
    p->outbox.push_back(std::move(message));
    if (!p->sending) {
        p->sending = true;
        rt::spawn(send_outbox(p));
    }
}

rt::task<> session::impl::send_outbox(std::shared_ptr<peer> p) {
    try {
        while (!p->outbox.empty() && !p->closed) {
            peer_message next = std::move(p->outbox.front());
            p->outbox.pop_front();
            co_await send_message(p->socket, std::move(next));
        }
    } catch (const std::exception& e) {
        // The peer's own task will see the failure on its next read.
        rt::log(rt::level::debug, "send to {} failed: {}", p->address.to_string(), e.what());
        p->closed = true;
        p->outbox.clear();
    }
    p->sending = false;
}

void session::impl::update_interest(const std::shared_ptr<peer>& p) {
    bool want = picker.peer_has_needed_piece(p->pieces);
    if (want && !p->am_interested) {
        p->am_interested = true;
        queue_message(p, simple_message(message_type::interested));
    } else if (!want && p->am_interested) {
        p->am_interested = false;
        queue_message(p, simple_message(message_type::not_interested));
    }
}

void session::impl::request_more_blocks(const std::shared_ptr<peer>& p) {
    if (p->closed || p->peer_choking || !p->am_interested) {
        return;
    }
    while (p->requested.size() < static_cast<std::size_t>(options.pipeline_depth)) {
        std::optional<block_request> next = picker.next_request(p->pieces);
        if (!next) {
            break;
        }
        p->requested.push_back(*next);
        peer_message request = simple_message(message_type::request);
        request.block = *next;
        queue_message(p, request);
    }
}

// Blocks were freed (a peer left or choked us, or a piece failed): other
// peers would otherwise only ask for them after their next message arrives.
void session::impl::request_more_from_all_peers() {
    for (const std::shared_ptr<peer>& p : peers) {
        request_more_blocks(p);
    }
}

void session::impl::return_requests(const std::shared_ptr<peer>& p) {
    for (const block_request& block : p->requested) {
        picker.request_cancelled(block);
    }
    p->requested.clear();
}

void session::impl::update_unchoked() {
    std::vector<choke_candidate> candidates;
    for (const std::shared_ptr<peer>& p : peers) {
        choke_candidate c;
        c.id = p->id;
        c.interested = p->peer_interested;
        c.unchoked = !p->am_choking;
        c.downloaded_from = p->downloaded - p->downloaded_at_last_choke;
        c.uploaded_to = p->uploaded - p->uploaded_at_last_choke;
        candidates.push_back(c);
    }

    std::vector<int> chosen = choose_unchoked_peers(candidates, picker.complete());

    for (const std::shared_ptr<peer>& p : peers) {
        bool should_unchoke = std::find(chosen.begin(), chosen.end(), p->id) != chosen.end();
        if (should_unchoke && p->am_choking) {
            p->am_choking = false;
            queue_message(p, simple_message(message_type::unchoke));
        } else if (!should_unchoke && !p->am_choking) {
            p->am_choking = true;
            queue_message(p, simple_message(message_type::choke));
        }
    }
}

rt::task<> session::impl::choke_every_10_seconds() {
    while (true) {
        co_await rt::sleep_for(10s);
        update_unchoked();
        for (const std::shared_ptr<peer>& p : peers) {
            p->downloaded_at_last_choke = p->downloaded;
            p->uploaded_at_last_choke = p->uploaded;
        }
    }
}

rt::task<> session::impl::measure_rates() {
    while (true) {
        co_await rt::sleep_for(1s);
        download_rate = static_cast<double>(downloaded - downloaded_last_second);
        upload_rate = static_cast<double>(uploaded - uploaded_last_second);
        downloaded_last_second = downloaded;
        uploaded_last_second = uploaded;
    }
}

// stop() may run in a signal handler, so it only sets a flag; this task acts on it.
rt::task<> session::impl::watch_for_stop() {
    while (!stop_requested) {
        co_await rt::sleep_for(200ms);
    }
    rt::log(rt::level::info, "stopping");
    rt::current_loop().stop();
}

session::session(const metainfo& info, session_options options)
    : impl_(std::make_unique<impl>(info, options)) {}

session::~session() = default;

rt::task<> session::run() {
    co_await impl_->run();
}

void session::stop() {
    impl_->stop_requested = true;
}

session_stats session::stats() const {
    session_stats s;
    s.pieces_done = impl_->picker.pieces_done();
    s.pieces_total = impl_->picker.piece_count();
    s.bytes_downloaded = impl_->downloaded;
    s.bytes_uploaded = impl_->uploaded;
    s.download_rate = impl_->download_rate;
    s.upload_rate = impl_->upload_rate;
    s.connected_peers = static_cast<int>(impl_->peers.size());
    s.complete = impl_->picker.complete();
    return s;
}

} // namespace bt
