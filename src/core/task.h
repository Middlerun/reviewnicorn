#pragma once

// A small coroutine toolkit. Everything in the app runs on the GUI thread: network replies, subprocess
// exits and timers arrive through the event loop and resume whichever coroutine was waiting on them.
//
// Rules that keep this safe:
//  - A coroutine takes its parameters by value. A reference would dangle once the caller moves on.
//  - A coroutine is never a capturing lambda: the captures live in the lambda, not in the coroutine.
//  - A coroutine always runs to its end. Dropping its Task detaches it; it doesn't stop it. To stop work
//    early, give it a CancelToken and have it call check() after each wait.

#include <QByteArray>
#include <QDebug>
#include <QString>
#include <QTimer>

#include <coroutine>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

/// An error with a message meant for the person using the app.
struct Error : std::exception {
    QString message;
    QByteArray bytes;

    explicit Error(QString text) : message(std::move(text)), bytes(message.toUtf8()) {}
    const char *what() const noexcept override { return bytes.constData(); }
};

/// Thrown by work that was asked to stop.
struct Cancelled : std::exception {
    const char *what() const noexcept override { return "cancelled"; }
};

inline QString describe(const std::exception &error) { return QString::fromUtf8(error.what()); }

namespace detail {

struct PromiseBase {
    std::coroutine_handle<> continuation;
    std::exception_ptr error;
    bool detached = false;
    bool finished = false;

    std::suspend_never initial_suspend() noexcept { return {}; }

    struct Final {
        bool await_ready() noexcept { return false; }
        template <typename P>
        std::coroutine_handle<> await_suspend(std::coroutine_handle<P> handle) noexcept {
            auto &promise = handle.promise();
            promise.finished = true;
            if (promise.continuation) return promise.continuation;
            if (promise.detached) {
                promise.reportUnhandled();
                handle.destroy();
            }
            return std::noop_coroutine();
        }
        void await_resume() noexcept {}
    };
    Final final_suspend() noexcept { return {}; }

    void unhandled_exception() { error = std::current_exception(); }

    /// An error nobody waited for would otherwise vanish without a trace.
    void reportUnhandled() noexcept {
        if (!error) return;
        try {
            std::rethrow_exception(error);
        } catch (const Cancelled &) {
        } catch (const std::exception &e) {
            qWarning("unhandled error in a background task: %s", e.what());
        } catch (...) {
            qWarning("unhandled error in a background task");
        }
    }
};

template <typename Promise>
class TaskBase {
public:
    TaskBase() = default;
    explicit TaskBase(std::coroutine_handle<Promise> handle) : handle(handle) {}
    TaskBase(TaskBase &&other) noexcept : handle(std::exchange(other.handle, {})) {}
    TaskBase &operator=(TaskBase &&other) noexcept {
        if (this != &other) {
            release();
            handle = std::exchange(other.handle, {});
        }
        return *this;
    }
    TaskBase(const TaskBase &) = delete;
    TaskBase &operator=(const TaskBase &) = delete;
    ~TaskBase() { release(); }

    bool await_ready() const noexcept { return handle.promise().finished; }
    void await_suspend(std::coroutine_handle<> waiter) noexcept { handle.promise().continuation = waiter; }

protected:
    std::coroutine_handle<Promise> handle;

private:
    void release() {
        if (!handle) return;
        if (handle.promise().finished) {
            handle.destroy();
        } else {
            handle.promise().detached = true;
        }
        handle = {};
    }
};

} // namespace detail

/// The result of a coroutine. It starts running as soon as it is called, so two calls made one after the
/// other run at the same time, and `co_await` on each collects the results.
template <typename T>
class Task;

namespace detail {

template <typename T>
struct Promise : PromiseBase {
    std::optional<T> value;
    Task<T> get_return_object();
    template <typename U>
    void return_value(U &&result) { value.emplace(std::forward<U>(result)); }
};

template <>
struct Promise<void> : PromiseBase {
    Task<void> get_return_object();
    void return_void() {}
};

} // namespace detail

template <typename T>
class Task : public detail::TaskBase<detail::Promise<T>> {
public:
    using promise_type = detail::Promise<T>;
    using detail::TaskBase<detail::Promise<T>>::TaskBase;

    T await_resume() {
        auto &promise = this->handle.promise();
        if (promise.error) std::rethrow_exception(promise.error);
        if constexpr (!std::is_void_v<T>) return std::move(*promise.value);
    }
};

template <typename T>
Task<T> detail::Promise<T>::get_return_object() {
    return Task<T>(std::coroutine_handle<Promise<T>>::from_promise(*this));
}

inline Task<void> detail::Promise<void>::get_return_object() {
    return Task<void>(std::coroutine_handle<Promise<void>>::from_promise(*this));
}

/// A value that arrives later from a callback. Copies share the same value, so a lambda can hold one and
/// resolve it while a coroutine waits on another.
template <typename T>
class Future {
    struct State {
        std::optional<T> value;
        std::coroutine_handle<> waiter;
    };
    std::shared_ptr<State> state = std::make_shared<State>();

public:
    /// The first value wins; later ones are ignored.
    void resolve(T value) const {
        if (state->value) return;
        state->value.emplace(std::move(value));
        if (auto waiter = std::exchange(state->waiter, {})) waiter.resume();
    }

    bool await_ready() const noexcept { return state->value.has_value(); }
    void await_suspend(std::coroutine_handle<> waiter) const noexcept { state->waiter = waiter; }
    T await_resume() const { return std::move(*state->value); }
};

/// Asks running work to stop. Copies share the same state.
class CancelToken {
    struct State {
        bool cancelled = false;
        std::vector<std::function<void()>> hooks;
    };
    std::shared_ptr<State> state = std::make_shared<State>();

public:
    void cancel() const {
        if (state->cancelled) return;
        state->cancelled = true;
        auto hooks = std::move(state->hooks);
        state->hooks.clear();
        for (auto &hook : hooks) hook();
    }
    bool cancelled() const { return state->cancelled; }
    /// Throws `Cancelled` if the work has been asked to stop.
    void check() const {
        if (state->cancelled) throw Cancelled();
    }
    /// Runs `hook` when the work is cancelled, or straight away if it already has been.
    void onCancel(std::function<void()> hook) const {
        if (state->cancelled) {
            hook();
        } else {
            state->hooks.push_back(std::move(hook));
        }
    }
};

inline Task<void> sleepMs(int milliseconds) {
    Future<bool> done;
    QTimer::singleShot(milliseconds, [done] { done.resolve(true); });
    co_await done;
}

/// Lets one coroutine at a time through a section; the others wait their turn in order.
class AsyncLock {
    bool held = false;
    std::vector<Future<bool>> waiting;

public:
    Task<void> acquire() {
        if (!held) {
            held = true;
            co_return;
        }
        Future<bool> turn;
        waiting.push_back(turn);
        co_await turn;
    }

    void release() {
        if (waiting.empty()) {
            held = false;
            return;
        }
        auto next = waiting.front();
        waiting.erase(waiting.begin());
        next.resolve(true);
    }
};
