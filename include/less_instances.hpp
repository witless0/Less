#pragma once
#include "less_runtime.hpp"
#include <atomic>
#include <exception>
#include <map>
#include <mutex>
#include <thread>

namespace less_rt {
template <class T> struct InstanceState {
    explicit InstanceState(T *value) : object(value) {}
    T *object;
    std::thread::id thread = std::this_thread::get_id();
    std::atomic<bool> alive{true};
    std::mutex visitLock;
    bool visiting = false;
};

template <class T> class InstanceHandle {
    std::weak_ptr<InstanceState<T>> state;

  public:
    InstanceHandle() = default;
    explicit InstanceHandle(const std::shared_ptr<InstanceState<T>> &instance) : state(instance) {}
    bool ls_alive() const {
        const auto instance = state.lock();
        return instance && instance->alive.load();
    }
    template <class F> bool ls_with(F callback) const {
        const auto instance = state.lock();
        if (!instance || instance->thread != std::this_thread::get_id())
            return false;
        {
            std::lock_guard guard(instance->visitLock);
            if (!instance->alive.load() || instance->visiting)
                return false;
            instance->visiting = true;
        }
        struct Visit {
            InstanceState<T> &instance;
            ~Visit() {
                std::lock_guard guard(instance.visitLock);
                instance.visiting = false;
            }
        } visit{*instance};
        callback(*instance->object);
        return true;
    }
};

template <class T> class InstanceRegistration {
    struct Registry {
        std::mutex lock;
        std::map<usize, std::weak_ptr<InstanceState<T>>> objects;
        usize next = 0;
    };
    static Registry &registry() {
        // The registry must outlive globals whose destruction can occur during shutdown.
        static auto *value = new Registry;
        return *value;
    }
    T *object;
    std::shared_ptr<InstanceState<T>> state;
    usize id = 0;

  public:
    explicit InstanceRegistration(T *value) : object(value) {}
    InstanceRegistration(const InstanceRegistration &) = delete;
    InstanceRegistration &operator=(const InstanceRegistration &) = delete;
    ~InstanceRegistration() { deactivate(); }
    void activate() {
        state = std::make_shared<InstanceState<T>>(object);
        auto &entries = registry();
        std::lock_guard guard(entries.lock);
        id = entries.next++;
        if (!entries.objects.emplace(id, state).second)
            panic("instance registry exhausted");
    }
    struct Activation {
        InstanceRegistration &entry;
        int exceptions = std::uncaught_exceptions();
        ~Activation() noexcept(false) {
            if (std::uncaught_exceptions() == exceptions)
                entry.activate();
        }
    };
    void deactivate() {
        if (!state)
            return;
        auto &entries = registry();
        std::lock_guard guard(entries.lock);
        {
            std::lock_guard visitGuard(state->visitLock);
            if (state->visiting)
                panic("cannot destroy an object while an instance visitor is active");
            state->alive.store(false);
        }
        entries.objects.erase(id);
        state.reset();
    }
    static Vector<InstanceHandle<T>> snapshot() {
        auto &entries = registry();
        std::lock_guard guard(entries.lock);
        Vector<InstanceHandle<T>> result;
        result.reserve(entries.objects.size());
        for (const auto &[id, weak] : entries.objects)
            if (auto instance = weak.lock())
                result.push(InstanceHandle<T>(instance));
        return result;
    }
};
} // namespace less_rt
