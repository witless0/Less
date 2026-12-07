#pragma once
// Runtime primitives for extern "runtime.core" and "runtime.numeric".
#include "less_runtime.hpp"
#include <atomic>
#include <chrono>
#include <random>
#include <thread>
namespace less_game {
using less_rt::String;
namespace core {
inline void *ls_heapAllocate(std::size_t bytes) {
    auto *pointer = std::malloc(bytes);
    if (pointer)
        less_rt::recordAllocation(false, bytes);
    return pointer;
}
inline void ls_heapFree(void *pointer) {
    std::free(pointer);
}

inline std::tuple<less_rt::u64, less_rt::u64, less_rt::u64, less_rt::u64> ls_allocationCounts() {
#ifdef LESS_ALLOCATION_STATS
    const auto &stats = less_rt::allocationStats;
    return {stats.owners, stats.rawBlocks, stats.requestedBytes, stats.arrayBlocks};
#else
    return {};
#endif
}
inline bool ls_allocationStatsEnabled() {
#ifdef LESS_ALLOCATION_STATS
    return true;
#else
    return false;
#endif
}

template <class T> struct ls_Background {
    struct State {
        std::optional<T> value;
        std::atomic<bool> done{false};
    };
    std::shared_ptr<State> state;
    bool ls_ready() const {
        return state && state->done.load(std::memory_order_acquire);
    }
    T ls_get() {
        if (!ls_ready() || !state->value)
            less_rt::panic("background result is not ready or was consumed");
        T result = std::move(*state->value);
        state->value.reset();
        return result;
    }
};
template <class R, class F> ls_Background<R> ls_background(F callback) {
    auto state = std::make_shared<typename ls_Background<R>::State>();
    std::thread([state, callback = std::move(callback)]() mutable {
        state->value.emplace(callback());
        state->done.store(true, std::memory_order_release);
    }).detach();
    return {std::move(state)};
}

template <class T> const void *ls_objectAddress(const T &value) {
    return &less_rt::deref(value);
}
template <class T> T &ls_slot(std::optional<T> &value) {
    if (!value)
        less_rt::panic("empty optional storage");
    return *value;
}
template <class T> const T &ls_readSlot(const std::optional<T> &value) {
    if (!value)
        less_rt::panic("empty optional storage");
    return *value;
}
template <class T> std::size_t ls_keySize(const T &value) {
    if constexpr (std::is_same_v<T, String>)
        return value.size();
    else {
        static_assert(std::is_arithmetic_v<T>);
        return sizeof(T);
    }
}
inline std::size_t ls_keySize(const String &value) {
    return value.size();
}
template <class T> less_rt::u8 ls_keyByte(const T &input, std::size_t i) {
    if constexpr (std::is_same_v<T, String>)
        return input[i];
    else {
        static_assert(std::is_arithmetic_v<T>);
        if (i >= sizeof(T))
            less_rt::panic("key byte index out of bounds");
        T value = input;
        if constexpr (std::is_floating_point_v<T>) {
            if (value == 0)
                value = 0;
        }
        return std::bit_cast<std::array<less_rt::u8, sizeof(T)>>(value)[i];
    }
}
inline less_rt::u8 ls_keyByte(const String &value, std::size_t i) {
    return value[i];
}

template <class T> T ls_extract(std::optional<T> &value) {
    if (!value)
        less_rt::panic("empty optional storage");
    T result = std::move(*value);
    value.reset();
    return result;
}
template <class T> T ls_take(T &value) {
    return std::move(value);
}
inline void ls_panic(const String &value) {
    less_rt::panic(value.bytes().c_str());
}
inline std::uint64_t ls_identity() {
    static std::atomic<std::uint64_t> next{1};
    return next.fetch_add(1);
}
inline double ls_monotonic() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline std::int64_t ls_wallMillis() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}
inline void ls_sleepSeconds(double value) {
    std::this_thread::sleep_for(std::chrono::duration<double>(value));
}
inline std::uint64_t ls_entropy() {
    std::random_device rd;
    return (std::uint64_t(rd()) << 32) ^ rd();
}
} // namespace core
namespace numeric {
inline double ls_sin(double value) {
    return std::sin(value);
}
inline double ls_cos(double value) {
    return std::cos(value);
}
inline double ls_tan(double value) {
    return std::tan(value);
}
inline double ls_asin(double value) {
    return std::asin(value);
}
inline double ls_acos(double value) {
    return std::acos(value);
}
inline double ls_atan(double value) {
    return std::atan(value);
}
inline double ls_sqrt(double value) {
    return std::sqrt(value);
}
inline double ls_cbrt(double value) {
    return std::cbrt(value);
}
inline double ls_exp(double value) {
    return std::exp(value);
}
inline double ls_log(double value) {
    return std::log(value);
}
inline double ls_log2(double value) {
    return std::log2(value);
}
inline double ls_log10(double value) {
    return std::log10(value);
}
inline double ls_floor(double value) {
    return std::floor(value);
}
inline double ls_ceil(double value) {
    return std::ceil(value);
}
inline double ls_round(double value) {
    return std::round(value);
}
inline double ls_trunc(double value) {
    return std::trunc(value);
}
inline double ls_atan2(double y, double x) {
    return std::atan2(y, x);
}
inline double ls_pow(double x, double y) {
    return std::pow(x, y);
}
inline double ls_fmod(double x, double y) {
    return std::fmod(x, y);
}
} // namespace numeric
} // namespace less_game
