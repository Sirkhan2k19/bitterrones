// How to write and use coroutines with rt::task (runtime/task.hpp).
//
// Build and run from the project root:
//   clang++ -std=c++20 -Wall -Wextra -I. examples/task_examples.cpp net/socket.cpp -o task_examples
//   ./task_examples
//
// Some Rules:
//   1. A function becomes a coroutine when it returns rt::task<T> and uses
//      co_await or co_return in its body.
//   2. Calling it does NOT run it. It runs when someone co_awaits it.
//   3. co_await a task exactly once. The result (or exception) comes out of
//      the co_await expression.
//   4. Take parameters BY VALUE, not by reference (see example 5).
//   5. Only the outermost task is started by non-coroutine code. Until the
//      Step 3 scheduler exists, use run_to_completion() below for that.

#include "net/socket.hpp"
#include "runtime/task.hpp"

#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

// Temporary helper for running examples from main() since I havent written the 
// event loop yet

template <typename T>
T run_to_completion(rt::task<T> t) {
    t.handle().resume();              // run the body until it finishes
    if (!t.done()) {
        throw std::logic_error("task suspended on something that needs an event loop");
    }
    return t.handle().promise().take_result();  // value, or rethrows
}

// returning a value

rt::task<int> add(int a, int b) {
    co_return a + b;
}

rt::task<int> add_three_numbers() {
    int first = co_await add(1, 2);       // runs add(1, 2), waits for it
    int total = co_await add(first, 10);
    co_return total;                      // 13
}

// task with no result (task<void>, the default)

rt::task<> print_greeting(std::string name) {
    std::printf("  hello, %s\n", name.c_str());
    co_return;  // optional at the end of a void task
}

rt::task<> greet_everyone() {
    co_await print_greeting("alice");
    co_await print_greeting("bob");
}

// how error handling works
//
// An exception thrown inside a task is thrown by its caller


rt::task<int> parse_port(std::string text) {
    int port = std::stoi(text);  // throws on "abc"
    if (port < 1 || port > 65535) {
        throw std::out_of_range("port out of range: " + text);
    }
    co_return port;
}

rt::task<int> parse_port_or_default(std::string text) {
    try {
        int port = co_await parse_port(text);
        co_return port;
    } catch (const std::exception& e) {
        std::printf("  bad port '%s' (%s), using 6881\n", text.c_str(), e.what());
        co_return 6881;
    }
}

// Parse peers returned by a tracker 

rt::task<std::vector<net::client::endpoint>> parse_compact_peers(std::vector<std::byte> data) {
    std::vector<net::client::endpoint> peers;
    for (std::size_t i = 0; i + 6 <= data.size(); i += 6) {
        std::span<const std::byte, 6> entry(data.data() + i, 6);
        peers.push_back(net::client::endpoint::from_compact_ipv4(entry));
    }
    co_return peers;
}

rt::task<std::size_t> count_reachable_looking_peers(std::vector<std::byte> tracker_reply) {
    std::vector<net::client::endpoint> peers = co_await parse_compact_peers(tracker_reply);

    std::size_t count = 0;
    for (const net::client::endpoint& peer : peers) {
        std::printf("  peer %s\n", peer.to_string().c_str());
        if (peer.port() != 0) {
            count++;
        }
    }
    co_return count;
}

// parameters should be passed by value and not by reference


// BAD: `name` may refer to a temporary that is destroyed before the body
// runs. This is bad 
[[maybe_unused]] rt::task<std::size_t> name_length_bad(const std::string& name) {
    co_return name.size();
}

// GOOD: the coroutine keeps its own copy of the string. This is good
rt::task<std::size_t> name_length_good(std::string name) {
    co_return name.size();
}


// tasks are lazy, meaning they do not have to be awaited right when it 
// is created

rt::task<int> noisy_value(int value) {
    std::printf("  noisy_value(%d) is running now\n", value);
    co_return value;
}

rt::task<int> create_then_await() {
    rt::task<int> first = noisy_value(1);   // nothing printed yet
    rt::task<int> second = noisy_value(2);  // still nothing
    std::printf("  both tasks created, none has run\n");

    int b = co_await second;  // prints "noisy_value(2)..."
    int a = co_await first;   // prints "noisy_value(1)..."
    co_return a + b;

    // Do NOT co_await `first` again: a task may be awaited only once.
    // Do NOT write `noisy_value(3);` on its own line: the task is
    // created and destroyed without ever running (task is [[nodiscard]],
    // so the compiler warns about this).
}

// ===========================================================================

int main() {
    std::printf("1. returning a value\n");
    std::printf("  result = %d\n", run_to_completion(add_three_numbers()));

    std::printf("2. task<void>\n");
    run_to_completion(greet_everyone());

    std::printf("3. errors\n");
    std::printf("  port = %d\n", run_to_completion(parse_port_or_default("8080")));
    std::printf("  port = %d\n", run_to_completion(parse_port_or_default("99999")));
    try {
        run_to_completion(parse_port("abc"));
    } catch (const std::exception& e) {
        std::printf("  caught at the top level: %s\n", e.what());
    }

    std::printf("4. parsing compact peers\n");
    std::vector<std::byte> reply = {
        std::byte{127}, std::byte{0}, std::byte{0}, std::byte{1}, std::byte{0x1A}, std::byte{0xE1},
        std::byte{10},  std::byte{0}, std::byte{0}, std::byte{7}, std::byte{0x1A}, std::byte{0xE2},
    };
    std::printf("  %zu peers\n", run_to_completion(count_reachable_looking_peers(reply)));

    std::printf("5. parameters by value\n");
    std::printf("  length = %zu\n", run_to_completion(name_length_good("ubuntu.iso")));

    std::printf("6. laziness\n");
    std::printf("  sum = %d\n", run_to_completion(create_then_await()));
    return 0;
}
