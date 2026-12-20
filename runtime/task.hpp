// task<T>: the return type of every coroutine in the client.
//
//  - Lazy: calling a task coroutine allocates its frame but runs nothing.
//    The body starts when the task is awaited (or spawned, Step 3).
//  - Owns exactly one coroutine frame. Move-only; the destructor destroys
//    the frame if it still owns one.
//  - When the body finishes, the awaiting coroutine resumes by symmetric
//    transfer, so arbitrarily long await chains do not grow the stack.
//  - Exceptions escaping the body are stored and rethrown from co_await.
//
// A task may be awaited at most once.
#pragma once

#include <cassert>
#include <concepts>
#include <coroutine>
#include <exception>
#include <type_traits>
#include <utility>
#include <variant>

namespace rt {

    template <typename T = void>
    class task;

    namespace detail {

    // Everything the promise needs that does not depend on T.
        struct promise_base {
            // The coroutine awaiting this one; empty for a task nobody awaits yet.
            std::coroutine_handle<> continuation;

            // At the end of the body: stay suspended (the awaiter still has to read
            // the result) and transfer straight to the continuation.
            struct final_awaiter {
                bool await_ready() const noexcept { return false; }

                template <typename Promise>
                std::coroutine_handle<> await_suspend(std::coroutine_handle<Promise> self) noexcept {
                    if (auto next = self.promise().continuation) return next;
                    return std::noop_coroutine();
                }

                void await_resume() const noexcept {}
            };

            std::suspend_always initial_suspend() const noexcept { return {}; }
            final_awaiter final_suspend() const noexcept { return {}; }
        };

        template <typename T>
        struct task_promise : promise_base {
            std::variant<std::monostate, T, std::exception_ptr> result;

            task<T> get_return_object() noexcept;

            template <typename U = T>
                requires std::convertible_to<U&&, T>
            void return_value(U&& value) noexcept(std::is_nothrow_constructible_v<T, U&&>) {
                result.template emplace<1>(std::forward<U>(value));
            }

            void unhandled_exception() noexcept {
                result.template emplace<2>(std::current_exception());
            }

            T take_result() {
                if (result.index() == 2) std::rethrow_exception(std::get<2>(result));
                assert(result.index() == 1 && "task result read before the task finished");
                return std::move(std::get<1>(result));
            }
        };

        template <>
        struct task_promise<void> : promise_base {
            std::exception_ptr exception;

            task<void> get_return_object() noexcept;

            void return_void() noexcept {}

            void unhandled_exception() noexcept { exception = std::current_exception(); }

            void take_result() {
                if (exception) std::rethrow_exception(exception);
            }
        };

    } // namespace detail

    template <typename T>
    class [[nodiscard]] task {
        static_assert(!std::is_reference_v<T>, "task<T&> is not supported; return a pointer or value");

    public:
        using promise_type = detail::task_promise<T>;
        using handle_type = std::coroutine_handle<promise_type>;

        task() noexcept = default;
        explicit task(handle_type h) noexcept : handle_(h) {}

        task(task&& other) noexcept : handle_(std::exchange(other.handle_, {})) {}

        task& operator=(task&& other) noexcept {
            if (this != &other) {
                destroy();
                handle_ = std::exchange(other.handle_, {});
            }
            return *this;
        }

        task(const task&) = delete;
        task& operator=(const task&) = delete;

        ~task() { destroy(); }

        bool valid() const noexcept { return static_cast<bool>(handle_); }
        bool done() const noexcept { return handle_ && handle_.done(); }

        // Borrow the frame handle (the task keeps ownership).
        handle_type handle() const noexcept { return handle_; }

        // Take ownership of the frame away from the task. The caller must
        // eventually destroy() it.
        handle_type release() noexcept { return std::exchange(handle_, {}); }

        struct awaiter {
            handle_type child;

            bool await_ready() const noexcept { return false; }

            // Record who to resume, then start the child by symmetric transfer.
            std::coroutine_handle<> await_suspend(std::coroutine_handle<> awaiting) noexcept {
                child.promise().continuation = awaiting;
                return child;
            }

            T await_resume() { return child.promise().take_result(); }
        };

        // The task object (usually a temporary in the awaiting coroutine's
        // co_await expression) outlives the await, so the awaiter can borrow it.
        awaiter operator co_await() const noexcept {
            assert(handle_ && "co_await on an empty task");
            assert(!handle_.done() && "task awaited twice");
            return awaiter{handle_};
        }

    private:
        void destroy() noexcept {
            if (handle_) {
                handle_.destroy();
                handle_ = {};
            }
        }

        handle_type handle_;
    };

    namespace detail {

        template <typename T>
        task<T> task_promise<T>::get_return_object() noexcept {
            return task<T>(std::coroutine_handle<task_promise<T>>::from_promise(*this));
        }

        inline task<void> task_promise<void>::get_return_object() noexcept {
            return task<void>(std::coroutine_handle<task_promise<void>>::from_promise(*this));
        }

    } // namespace detail

} // namespace rt