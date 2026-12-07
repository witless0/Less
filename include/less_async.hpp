#pragma once
#include "less_runtime.hpp"
#include <chrono>
#include <coroutine>
#include <queue>
#include <thread>
namespace less_game::task {
using Clock = std::chrono::steady_clock;
struct State {
    std::coroutine_handle<> handle;
    std::weak_ptr<State> continuation;
    std::uint64_t completionOrder = 0;
    bool started = false, queued = false, running = false;
    ~State() {
        if (handle)
            handle.destroy();
    }
};
struct Scheduled {
    Clock::time_point due;
    std::uint64_t order;
    std::weak_ptr<State> state;
    bool operator<(const Scheduled &other) const {
        return due != other.due ? due > other.due : order > other.order;
    }
};
class Scheduler {
    std::priority_queue<Scheduled> queue;
    std::uint64_t order = 0;

  public:
    std::uint64_t recordCompletion() {
        return order++;
    }
    void schedule(const std::shared_ptr<State> &s, Clock::time_point due = Clock::now()) {
        if (!s || s->handle.done() || s->queued)
            return;
        s->queued = s->started = true;
        queue.push({due, order++, s});
    }
    bool step(bool wait) {
        while (!queue.empty()) {
            auto item = queue.top();
            auto s = item.state.lock();
            if (!s) {
                queue.pop();
                continue;
            }
            if (item.due > Clock::now()) {
                if (!wait)
                    return false;
                std::this_thread::sleep_until(item.due);
            }
            queue.pop();
            s->queued = false;
            if (!s->handle.done()) {
                s->running = true;
                s->handle.resume();
                s->running = false;
            }
            return true;
        }
        return false;
    }
};
inline thread_local Scheduler scheduler;
template <class T> class ls_Task;
struct FinalSuspend {
    bool await_ready() const noexcept {
        return false;
    }
    template <class P> void await_suspend(std::coroutine_handle<P> h) const noexcept {
        if (auto s = h.promise().state.lock()) {
            s->completionOrder = scheduler.recordCompletion();
            if (auto parent = s->continuation.lock())
                scheduler.schedule(parent);
        }
    }
    void await_resume() const noexcept {}
};
template <class T> struct Promise {
    std::optional<T> value;
    std::weak_ptr<State> state;
    ls_Task<T> get_return_object();
    std::suspend_always initial_suspend() noexcept {
        return {};
    }
    FinalSuspend final_suspend() noexcept {
        return {};
    }
    template <class U> void return_value(U &&v) {
        value.emplace(std::forward<U>(v));
    }
    void unhandled_exception() noexcept {
        less_rt::panic("unhandled async failure");
    }
};
template <> struct Promise<void> {
    std::weak_ptr<State> state;
    ls_Task<void> get_return_object();
    std::suspend_always initial_suspend() noexcept {
        return {};
    }
    FinalSuspend final_suspend() noexcept {
        return {};
    }
    void return_void() noexcept {}
    void unhandled_exception() noexcept {
        less_rt::panic("unhandled async failure");
    }
};
template <class T> class ls_Task {
    std::shared_ptr<State> state;
    using Handle = std::coroutine_handle<Promise<T>>;
    void require() const {
        if (!state)
            less_rt::panic("empty, cancelled or consumed Task");
    }
    T take() {
        require();
        if (!state->handle.done())
            less_rt::panic("Task is not complete");
        if constexpr (std::is_void_v<T>) {
            state.reset();
            return;
        } else {
            auto h = Handle::from_address(state->handle.address());
            if (!h.promise().value)
                less_rt::panic("Task completed without a return value");
            T result = std::move(*h.promise().value);
            state.reset();
            return result;
        }
    }

  public:
    using promise_type = Promise<T>;
    ls_Task() = default;
    explicit ls_Task(std::shared_ptr<State> s) : state(std::move(s)) {}
    ls_Task(ls_Task &&) noexcept = default;
    ls_Task &operator=(ls_Task &&) noexcept = default;
    ls_Task(const ls_Task &) = delete;
    bool ls_ready() const {
        return state && state->handle.done();
    }
    std::weak_ptr<State> observe() const {
        require();
        return state;
    }
    void ls_start() {
        require();
        if (!state->started)
            scheduler.schedule(state);
    }
    void ls_cancel() {
        if (state && state->running)
            less_rt::panic("cannot cancel a running Task");
        state.reset();
    }
    T ls_get() {
        ls_start();
        while (!state->handle.done())
            if (!scheduler.step(true))
                less_rt::panic("async deadlock: no runnable tasks");
        return take();
    }
    struct Awaiter {
        ls_Task child;
        bool await_ready() const {
            return child.ls_ready();
        }
        template <class P> void await_suspend(std::coroutine_handle<P> parent) {
            child.require();
            if (!child.state->continuation.expired())
                less_rt::panic("Task already has a waiter");
            child.state->continuation = parent.promise().state;
            child.ls_start();
        }
        T await_resume() {
            return child.take();
        }
    };
    auto operator co_await() && {
        require();
        return Awaiter{std::move(*this)};
    }
};
template <class T> ls_Task<T> Promise<T>::get_return_object() {
    auto s = std::make_shared<State>();
    s->handle = std::coroutine_handle<Promise<T>>::from_promise(*this);
    state = s;
    return ls_Task<T>(std::move(s));
}
inline ls_Task<void> Promise<void>::get_return_object() {
    auto s = std::make_shared<State>();
    s->handle = std::coroutine_handle<Promise<void>>::from_promise(*this);
    state = s;
    return ls_Task<void>(std::move(s));
}
using Watch = std::weak_ptr<State>;
template <class Watches> struct FirstCompletion {
    Watches watches;

    static std::shared_ptr<State> lock(const Watch &watch) {
        auto state = watch.lock();
        if (!state)
            less_rt::panic("a task in the race was cancelled externally");
        return state;
    }
    std::size_t winner() const {
        auto best = watches.size();
        std::uint64_t order = 0;
        for (std::size_t i = 0; i < watches.size(); ++i) {
            const auto state = lock(watches[i]);
            if (!state->running && state->handle.done() &&
                (best == watches.size() || state->completionOrder < order)) {
                best = i;
                order = state->completionOrder;
            }
        }
        return best;
    }
    bool await_ready() const {
        if (watches.size() == 0)
            less_rt::panic("cannot wait for an empty task race");
        return winner() != watches.size();
    }
    template <class P> void await_suspend(std::coroutine_handle<P> h) const {
        for (std::size_t i = 0; i < watches.size(); ++i) {
            const auto state = lock(watches[i]);
            if (!state->continuation.expired())
                less_rt::panic("a task in the race already has a waiter");
            state->continuation = h.promise().state;
            if (!state->started)
                scheduler.schedule(state);
        }
    }
    std::size_t await_resume() const {
        const auto index = winner();
        if (index == watches.size())
            less_rt::panic("task race resumed without a winner");
        return index;
    }
};
inline ls_Task<bool> waitEither(std::weak_ptr<State> first, std::weak_ptr<State> second) {
    FirstCompletion race{std::array<Watch, 2>{std::move(first), std::move(second)}};
    co_return (co_await race) == 0;
}
struct Sleep {
    double seconds;
    bool await_ready() const noexcept {
        return seconds <= 0;
    }
    template <class P> void await_suspend(std::coroutine_handle<P> h) const {
        auto due = Clock::now() +
                   std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
        scheduler.schedule(h.promise().state.lock(), due);
    }
    void await_resume() const noexcept {}
};
} // namespace less_game::task

namespace less_game::coroutines {
template <class T> using ls_Task = task::ls_Task<T>;
template <class T> using ls_TaskFrame = task::ls_Task<T>;
using ls_TaskWatch = task::Watch;
inline ls_TaskFrame<void> ls_suspend(double seconds) {
    co_await task::Sleep{seconds};
    co_return;
}
inline bool ls_step(bool wait) {
    return task::scheduler.step(wait);
}
template <class A, class B>
ls_TaskFrame<bool> ls_waitEither(const ls_TaskFrame<A> &first, const ls_TaskFrame<B> &second) {
    return task::waitEither(first.observe(), second.observe());
}
template <class T> ls_TaskWatch ls_watch(const ls_TaskFrame<T> &frame) {
    return frame.observe();
}
inline ls_TaskFrame<std::size_t> ls_waitAny(less_rt::Vector<ls_TaskWatch> watches) {
    task::FirstCompletion race{std::move(watches)};
    co_return co_await race;
}
} // namespace less_game::coroutines
