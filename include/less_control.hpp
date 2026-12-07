#pragma once
#include <utility>
namespace less_rt {
template <class F> class ScopeExit {
    F action;

  public:
    explicit ScopeExit(F f) : action(std::move(f)) {}
    ScopeExit(const ScopeExit &) = delete;
    ScopeExit &operator=(const ScopeExit &) = delete;
    ~ScopeExit() noexcept {
        action();
    }
};
} // namespace less_rt
