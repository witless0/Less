#pragma once
// Compiler support, not the Less std.* library. No tracing GC or C++ unwinding.
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace less_rt {
template <class T, class... E> T *get_error(std::variant<E...> *error) {
    if constexpr ((std::is_same_v<T, E> || ...))
        return std::get_if<T>(error);
    else
        return nullptr;
}
using i8 = std::int8_t;
using u8 = std::uint8_t;
using i16 = std::int16_t;
using u16 = std::uint16_t;
using i32 = std::int32_t;
using u32 = std::uint32_t;
using i64 = std::int64_t;
using u64 = std::uint64_t;
using usize = std::uintptr_t;
using isize = std::intptr_t;
static_assert(sizeof(bool) == 1 && sizeof(float) == 4 && sizeof(double) == 8);
[[noreturn]] inline void panic(const char *message) {
    std::fprintf(stderr, "Less runtime error: %s\n", message);
    std::_Exit(70);
}
struct Unit {};
struct Null {
    template <class T> constexpr operator T *() const {
        return nullptr;
    }
    template <class T> constexpr operator std::optional<T>() const {
        return std::nullopt;
    }
};
inline constexpr Null null{};
template <class T> class NullableRef {
    template <class> friend class NullableRef;
    T *address = nullptr;

  public:
    using value_type = T &;
    constexpr NullableRef() = default;
    constexpr NullableRef(Null) {}
    template <class U> requires std::is_convertible_v<U *, T *>
    constexpr explicit NullableRef(U &value) : address(std::addressof(value)) {}
    template <class U> requires std::is_convertible_v<U *, T *>
    constexpr NullableRef(NullableRef<U> value) : address(value.address) {}
    constexpr explicit operator bool() const { return address != nullptr; }
    constexpr T &operator*() const { return *address; }
};
template <class T> bool is_null(NullableRef<T> x) {
    return !x;
}
template <class T> bool is_null(T *x) {
    return x == nullptr;
}
template <class T> bool is_null(const std::optional<T> &x) {
    return !x;
}
template <class T> decltype(auto) unwrap(T &x) {
    if (!x)
        panic("null access");
    return *x;
}
template <class T> decltype(auto) unwrap(const T &x) {
    if (!x)
        panic("null access");
    return *x;
}
template <class T, class F>
auto coalesce(T &&x, F &&otherwise) -> typename std::remove_cvref_t<T>::value_type {
    if (x)
        return *std::forward<T>(x);
    return otherwise();
}
template <class T, class F> auto safe_map(T &&x, F &&f) {
    using R = std::invoke_result_t<F, decltype(*x)>;
    if constexpr (std::is_void_v<R>) {
        if (x)
            f(*x);
        return Unit{};
    } else {
        if (x)
            return std::optional<std::decay_t<R>>(f(*x));
        return std::optional<std::decay_t<R>>{};
    }
}

struct AllocationStats {
    u64 owners = 0, rawBlocks = 0, requestedBytes = 0, arrayBlocks = 0;
};
#ifdef LESS_ALLOCATION_STATS
inline thread_local AllocationStats allocationStats;
inline void recordAllocation(bool owner, usize bytes) noexcept {
    if (owner)
        ++allocationStats.owners;
    else
        ++allocationStats.rawBlocks;
    allocationStats.requestedBytes += bytes;
}
#else
inline void recordAllocation(bool, usize) noexcept {}
#endif

inline void recordArrayAllocation(usize bytes) noexcept {
#ifdef LESS_ALLOCATION_STATS
    ++allocationStats.arrayBlocks;
    allocationStats.requestedBytes += bytes;
#else
    (void)bytes;
#endif
}

template <class T> struct ArrayAllocator {
    using value_type = T;
    using is_always_equal = std::true_type;

    ArrayAllocator() = default;
    template <class U> ArrayAllocator(const ArrayAllocator<U> &) noexcept {}
    T *allocate(std::size_t count) {
        auto *storage = std::allocator<T>{}.allocate(count);
        recordArrayAllocation(count * sizeof(T));
        return storage;
    }
    void deallocate(T *storage, std::size_t count) noexcept {
        std::allocator<T>{}.deallocate(storage, count);
    }
    bool operator==(const ArrayAllocator &) const noexcept = default;
};

template <class T> class Owner {
    template <class> friend class Owner;
    std::unique_ptr<T> value;

  public:
    Owner()
        requires std::is_default_constructible_v<T>
        : value(std::make_unique<T>()) {
        recordAllocation(true, sizeof(T));
    }
    explicit Owner(std::unique_ptr<T> p) : value(std::move(p)) {
        if (!value)
            panic("null owner");
    }
    Owner(Owner &&) noexcept = default;
    template <class U>
        requires (!std::is_same_v<U, T> && std::is_convertible_v<U *, T *> &&
                  std::has_virtual_destructor_v<T>)
    Owner(Owner<U> &&source) : Owner(std::unique_ptr<T>(std::move(source.value))) {}
    Owner &operator=(Owner &&) noexcept = default;
    Owner(const Owner &) = delete;
    Owner &operator=(const Owner &) = delete;
    T &get() {
        if (!value)
            panic("access to moved owner");
        return *value;
    }
    const T &get() const {
        if (!value)
            panic("access to moved owner");
        return *value;
    }
    template <class... A> static Owner make(A &&...args) {
        auto object = std::make_unique<T>(std::forward<A>(args)...);
        recordAllocation(true, sizeof(T));
        return Owner(std::move(object));
    }
};
template <class T> struct ObjectType {
    using type = T;
};
template <class T> struct ObjectType<Owner<T>> {
    using type = T;
};
template <class T> using object_type_t = typename ObjectType<T>::type;
template <class T> decltype(auto) pass_value(T &value) {
    if constexpr (std::is_copy_constructible_v<T>)
        return static_cast<const T &>(value);
    else {
        if constexpr (!std::is_same_v<object_type_t<T>, T>)
            (void)value.get();
        return std::move(value);
    }
}
template <class T> T &deref(T &x) {
    return x;
}
template <class T> const T &deref(const T &x) {
    return x;
}
template <class T>
T &&deref(T &&x)
    requires(!std::is_lvalue_reference_v<T>)
{
    return std::move(x);
}
template <class T> T &deref(Owner<T> &x) {
    return x.get();
}
template <class T> T &deref(Owner<T> &&x) {
    return x.get();
}
template <class T> const T &deref(const Owner<T> &x) {
    return x.get();
}
template <class Ref, class T> Ref borrow_optional(T &&source) {
    return source ? Ref(deref(*std::forward<T>(source))) : Ref{};
}
template <class T> T clone(const T &x) {
    return T(x);
}
template <class T> struct CopySource {
    const T &value;
    operator const T &() const { return value; }
    template <class Base> const Base &get() const { return value; }
};
template <class T> Owner<T> clone_owner(const T &x) {
    if constexpr (requires { requires std::is_same_v<typename T::__lr_deep_copy, T>; })
        return Owner<T>::make(CopySource<T>{x});
    else
        return Owner<T>::make(x);
}
template <class T> Owner<T> clone(const Owner<T> &x) {
    return clone_owner(x.get());
}

// Callable adaptation is part of lowering generic calls, not a std algorithm.
template <class F, class... A> decltype(auto) invoke(F &callback, A &&...args) {
    if constexpr (std::is_invocable_v<F &, A...>)
        return callback(std::forward<A>(args)...);
    else if constexpr (std::is_invocable_v<F &, decltype(deref(std::forward<A>(args)))...>)
        return callback(deref(std::forward<A>(args))...);
    else
        return callback(clone(args)...);
}
template <class T> class Slice {
    T *ptr = nullptr;
    std::size_t count = 0;

  public:
    Slice() = default;
    Slice(T *p, std::size_t n) : ptr(p), count(n) {
        if (n && !p)
            panic("null slice");
    }
    T &operator[](std::size_t i) const {
        if (i >= count)
            panic("slice index out of bounds");
        return ptr[i];
    }
    std::size_t length() const {
        return count;
    }
    std::size_t size() const {
        return count;
    }
    T *data() const {
        return ptr;
    }
    T *begin() const {
        return ptr;
    }
    T *end() const {
        return count ? ptr + count : ptr;
    }
};
template <class T, std::size_t N> struct Array {
    std::array<T, N> storage{};
    T &operator[](std::size_t i) {
        if (i >= N)
            panic("array index out of bounds");
        return storage[i];
    }
    const T &operator[](std::size_t i) const {
        if (i >= N)
            panic("array index out of bounds");
        return storage[i];
    }
    constexpr std::size_t size() const {
        return N;
    }
    constexpr std::size_t length() const {
        return N;
    }
    T *data() {
        return storage.data();
    }
    const T *data() const {
        return storage.data();
    }
    auto begin() {
        return storage.begin();
    }
    auto end() {
        return storage.end();
    }
    auto begin() const {
        return storage.begin();
    }
    auto end() const {
        return storage.end();
    }
};
template <class T> class Vector {
    std::vector<T, ArrayAllocator<T>> storage;

  public:
    Vector() = default;
    explicit Vector(std::size_t n) : storage(n) {}
    template <std::size_t N> static Vector from_array(std::array<T, N> &&values) {
        Vector result;
        result.storage.reserve(N);
        for (auto &value : values)
            result.storage.emplace_back(std::move(value));
        return result;
    }
    T &operator[](std::size_t i) {
        if (i >= storage.size())
            panic("vector index out of bounds");
        return storage[i];
    }
    const T &operator[](std::size_t i) const {
        if (i >= storage.size())
            panic("vector index out of bounds");
        return storage[i];
    }
    std::size_t size() const {
        return storage.size();
    }
    std::size_t length() const {
        return storage.size();
    }
    void push(T x) {
        storage.push_back(std::move(x));
    }
    void pushBack(T x) {
        push(std::move(x));
    }
    void pop() {
        if (storage.empty())
            panic("pop of empty vector");
        storage.pop_back();
    }
    void resize(std::size_t n) {
        storage.resize(n);
    }
    std::size_t capacity() const {
        return storage.capacity();
    }
    void reserve(std::size_t n) {
        storage.reserve(n);
    }
    void insert(std::size_t index, T value) {
        if (index > storage.size())
            panic("vector insertion index out of bounds");
        storage.insert(storage.begin() + index, std::move(value));
    }
    void removeAt(std::size_t index) {
        if (index >= storage.size())
            panic("vector removal index out of bounds");
        storage.erase(storage.begin() + index);
    }
    T takeLast() {
        if (storage.empty())
            panic("pop of empty vector");
        T value = std::move(storage.back());
        storage.pop_back();
        return value;
    }
    void clear() {
        storage.clear();
    }
    T *data() {
        return storage.data();
    }
    const T *data() const {
        return storage.data();
    }
    auto begin() {
        return storage.begin();
    }
    auto end() {
        return storage.end();
    }
    auto begin() const {
        return storage.begin();
    }
    auto end() const {
        return storage.end();
    }
};
// std::vector<bool> uses bit proxies instead of contiguous bool objects. Less
// bool arrays need byte-sized elements, real references and safe slicing.
template <> class Vector<bool> {
    std::unique_ptr<bool[]> storage;
    std::size_t count = 0, allocated = 0;

  public:
    void reserve(std::size_t n) {
        if (n <= allocated)
            return;
        auto replacement = std::make_unique<bool[]>(n);
        recordArrayAllocation(n * sizeof(bool));
        for (std::size_t i = 0; i < count; ++i)
            replacement[i] = storage[i];
        storage = std::move(replacement);
        allocated = n;
    }

  public:
    Vector() = default;
    explicit Vector(std::size_t n) {
        resize(n);
    }
    Vector(const Vector &other) : Vector(other.count) {
        for (std::size_t i = 0; i < count; ++i)
            storage[i] = other.storage[i];
    }
    Vector(Vector &&other) noexcept
        : storage(std::move(other.storage)), count(std::exchange(other.count, 0)),
          allocated(std::exchange(other.allocated, 0)) {}
    Vector &operator=(Vector other) {
        storage.swap(other.storage);
        std::swap(count, other.count);
        std::swap(allocated, other.allocated);
        return *this;
    }
    template <std::size_t N> static Vector from_array(std::array<bool, N> &&values) {
        Vector result;
        result.reserve(N);
        for (bool value : values)
            result.push(value);
        return result;
    }
    bool &operator[](std::size_t i) {
        if (i >= count)
            panic("vector index out of bounds");
        return storage[i];
    }
    const bool &operator[](std::size_t i) const {
        if (i >= count)
            panic("vector index out of bounds");
        return storage[i];
    }
    std::size_t size() const {
        return count;
    }
    std::size_t length() const {
        return count;
    }
    void push(bool value) {
        if (count == allocated) {
            auto maximum = std::numeric_limits<std::size_t>::max();
            if (count == maximum)
                panic("vector length overflow");
            reserve(allocated > maximum / 2 ? maximum : allocated ? allocated * 2 : 4);
        }
        storage[count++] = value;
    }
    void pushBack(bool value) {
        push(value);
    }
    void pop() {
        if (!count)
            panic("pop of empty vector");
        --count;
    }
    void resize(std::size_t n) {
        reserve(n);
        for (std::size_t i = count; i < n; ++i)
            storage[i] = false;
        count = n;
    }
    std::size_t capacity() const {
        return allocated;
    }
    void insert(std::size_t index, bool value) {
        if (index > count)
            panic("vector insertion index out of bounds");
        push(false);
        for (std::size_t i = count - 1; i > index; --i)
            storage[i] = storage[i - 1];
        storage[index] = value;
    }
    void removeAt(std::size_t index) {
        if (index >= count)
            panic("vector removal index out of bounds");
        for (std::size_t i = index + 1; i < count; ++i)
            storage[i - 1] = storage[i];
        --count;
    }
    bool takeLast() {
        if (!count)
            panic("pop of empty vector");
        return storage[--count];
    }
    void clear() {
        count = 0;
    }
    bool *data() {
        return storage.get();
    }
    const bool *data() const {
        return storage.get();
    }
    bool *begin() {
        return data();
    }
    bool *end() {
        return count ? data() + count : data();
    }
    const bool *begin() const {
        return data();
    }
    const bool *end() const {
        return count ? data() + count : data();
    }
};
template <class T> T array_element(T value) {
    return value;
}
class String {
    std::string storage;

  public:
    String() = default;
    String(const char *s, std::size_t n) : storage(s, n) {}
    explicit String(std::string s) : storage(std::move(s)) {}
    u8 &operator[](std::size_t i) {
        if (i >= storage.size())
            panic("string index out of bounds");
        return reinterpret_cast<u8 &>(storage[i]);
    }
    const u8 &operator[](std::size_t i) const {
        if (i >= storage.size())
            panic("string index out of bounds");
        return reinterpret_cast<const u8 &>(storage[i]);
    }
    std::size_t size() const {
        return storage.size();
    }
    std::size_t length() const {
        return storage.size();
    }
    u8 *data() {
        return reinterpret_cast<u8 *>(storage.data());
    }
    const u8 *data() const {
        return reinterpret_cast<const u8 *>(storage.data());
    }
    auto begin() {
        return storage.begin();
    }
    auto end() {
        return storage.end();
    }
    auto begin() const {
        return storage.begin();
    }
    auto end() const {
        return storage.end();
    }
    const std::string &bytes() const {
        return storage;
    }
    String &operator+=(const String &other) {
        storage += other.storage;
        return *this;
    }
    friend String operator+(String a, const String &b) {
        return a += b;
    }
    friend bool operator==(const String &, const String &) = default;
    friend auto operator<=>(const String &a, const String &b) {
        return a.storage <=> b.storage;
    }
};
struct Hash {
    template <class T> std::size_t operator()(const T &x) const {
        return std::hash<T>{}(x);
    }
    std::size_t operator()(const String &x) const {
        return std::hash<std::string>{}(x.bytes());
    }
    template <class... T> std::size_t operator()(const std::tuple<T...> &tuple) const {
        std::size_t seed = 0;
        std::apply([&](const auto &...element) {
            ((seed ^= (*this)(element) + 0x9e3779b9u + (seed << 6) + (seed >> 2)), ...);
        }, tuple);
        return seed;
    }
};
template <class K, class V> class Map {
    std::unordered_map<K, V, Hash> storage;

  public:
    V &operator[](const K &key) {
        return storage[key];
    }
    const V &operator[](const K &key) const {
        auto i = storage.find(key);
        if (i == storage.end())
            panic("missing map key");
        return i->second;
    }
    bool contains(const K &key) const {
        return storage.find(key) != storage.end();
    }
    std::size_t size() const {
        return storage.size();
    }
    std::size_t length() const {
        return storage.size();
    }
    void erase(const K &key) {
        storage.erase(key);
    }
    auto begin() {
        return storage.begin();
    }
    auto end() {
        return storage.end();
    }
    auto begin() const {
        return storage.begin();
    }
    auto end() const {
        return storage.end();
    }
};
template <class C> auto slice(C &c, std::size_t first, std::optional<std::size_t> last, bool inclusive) {
    std::size_t end = last.value_or(c.size());
    if (inclusive) {
        if (end == std::numeric_limits<std::size_t>::max())
            panic("slice end overflow");
        ++end;
    }
    if (first > end || end > c.size())
        panic("slice bounds out of range");
    return Slice<std::remove_pointer_t<decltype(c.data())>>(first ? c.data() + first : c.data(), end - first);
}
template <class T> struct Range {
    T first, last;
    bool inclusive;
    struct Sentinel {};
    struct Iterator {
        T value, last;
        bool inclusive, done = false;
        T operator*() const {
            return value;
        }
        Iterator &operator++() {
            if (inclusive && value == last)
                done = true;
            else
                ++value;
            return *this;
        }
        bool operator!=(Sentinel) const {
            return !done && (inclusive ? value <= last : value < last);
        }
    };
    Iterator begin() const {
        return {first, last, inclusive, false};
    }
    Sentinel end() const {
        return {};
    }
};
template <class A, class B> auto range(A a, B b, bool inclusive) {
    using T = std::common_type_t<A, B>;
    return Range<T>{static_cast<T>(a), static_cast<T>(b), inclusive};
}
// Language iteration protocol: no knowledge of individual standard modules.
template <class C> struct CursorView {
    C *source;
    struct End {};
    struct Iterator {
        C *source;
        decltype(auto) operator*() const {
            return source->ls_next();
        }
        Iterator &operator++() {
            return *this;
        }
        bool operator!=(End) const {
            return source->ls_hasNext();
        }
    };
    Iterator begin() const {
        return {source};
    }
    End end() const {
        return {};
    }
};
template <class C> CursorView<C> cursor(C &value) {
    return {&value};
}
template <class C> struct IndexedView {
    C *source;
    struct Iterator {
        C *source;
        std::size_t index;
        decltype(auto) operator*() const {
            return source->ls_at(index);
        }
        Iterator &operator++() {
            ++index;
            return *this;
        }
        bool operator!=(const Iterator &other) const {
            return index != other.index;
        }
    };
    Iterator begin() const {
        return {source, 0};
    }
    Iterator end() const {
        return {source, source->ls_size()};
    }
};
template <class C> IndexedView<C> indexed(C &value) {
    return {&value};
}
template <class C> struct Enumerated {
    C &collection;
    struct Iterator {
        decltype(std::begin(std::declval<C &>())) it;
        std::size_t index;
        auto operator*() const {
            return std::tuple<std::size_t, decltype(*it)>(index, *it);
        }
        Iterator &operator++() {
            ++it;
            ++index;
            return *this;
        }
        bool operator!=(const Iterator &b) const {
            return it != b.it;
        }
    };
    Iterator begin() const {
        return {std::begin(collection), 0};
    }
    Iterator end() const {
        return {std::end(collection), 0};
    }
};
template <class C> auto enumerate(C &c) {
    return Enumerated<C>{c};
}
template <class A, class B> constexpr auto power(A a, B b) {
    if constexpr (requires { a.ls___power(b); })
        return a.ls___power(b);
    else if constexpr (std::is_integral_v<A> && std::is_integral_v<B>) {
        if constexpr (std::is_signed_v<B>) {
            if (b < 0)
                panic("negative integer exponent");
        }
        A result = 1;
        while (b) {
            if (b & 1)
                result *= a;
            b >>= 1;
            if (b)
                a *= a;
        }
        return result;
    } else
        return std::pow(a, b);
}
template <class A, class B> decltype(auto) power_assign(A &a, B b) {
    a = power(a, b);
    return (a);
}
// Check the range of the truncated result before invoking C++'s cast.
template <class Integer, class Float> constexpr Integer float_to_integer(Float value) {
    Float upper = 1;
    for (int bit = 0; bit < std::numeric_limits<Integer>::digits; ++bit)
        upper *= 2;
    const Float lower = std::is_signed_v<Integer> ? -upper : Float(0);
    const Float rejected = lower - Float(1);
    const bool lowerOK = rejected == lower ? value >= lower : value > rejected;
    if (!(lowerOK && value < upper))
        panic("floating-point value out of integer range");
    return static_cast<Integer>(value);
}

template <class A, class B> constexpr auto divide(A a, B b) {
    if constexpr (std::is_integral_v<A> && std::is_integral_v<B>) {
        using R = decltype(a / b);
        R x = a, y = b;
        if (y == 0)
            panic("integer division by zero");
        if constexpr (std::is_signed_v<R>)
            if (x == std::numeric_limits<R>::min() && y == -1)
                return x;
        return x / y;
    } else
        return a / b;
}
template <class A, class B> constexpr auto modulo(A a, B b) {
    if constexpr (std::is_integral_v<A> && std::is_integral_v<B>) {
        using R = decltype(a % b);
        R x = a, y = b;
        if (y == 0)
            panic("integer remainder by zero");
        if constexpr (std::is_signed_v<R>)
            if (x == std::numeric_limits<R>::min() && y == -1)
                return R(0);
        return x % y;
    } else
        return a % b;
}
template <class A, class B> decltype(auto) divide_assign(A &a, B b) {
    a = divide(a, b);
    return (a);
}
template <class A, class B> decltype(auto) modulo_assign(A &a, B b) {
    a = modulo(a, b);
    return (a);
}
template <class A, class B> constexpr auto shift(A a, B b, bool left) {
    using R = decltype(+a);
    if constexpr (std::is_signed_v<B>)
        if (b < 0)
            panic("negative shift count");
    if (static_cast<std::uintmax_t>(b) >= sizeof(R) * 8)
        panic("shift count exceeds integer width");
    return left ? static_cast<R>(static_cast<std::make_unsigned_t<R>>(a) << b) : static_cast<R>(a >> b);
}
inline String char_to_string(u8 value) {
    char byte = static_cast<char>(value);
    return String(&byte, 1);
}
template <class T> String to_string(const T &value) {
    const auto &x = deref(value);
    using Value = std::remove_cvref_t<decltype(x)>;
    if constexpr (std::is_same_v<Value, String>)
        return x;
    else if constexpr (requires { static_cast<String>(x); })
        return static_cast<String>(x);
    else if constexpr (std::is_same_v<Value, bool>)
        return String(x ? "true" : "false", x ? 4 : 5);
    else if constexpr (std::is_arithmetic_v<Value>) {
        // to_chars is locale-independent; byte-sized integers are numbers here.
        // Less char is handled separately because it shares its C++ type with u8.
        char buffer[128];
        auto result = std::to_chars(buffer, buffer + sizeof(buffer), x);
        if (result.ec != std::errc{})
            panic("number cannot be formatted as string");
        return String(buffer, static_cast<std::size_t>(result.ptr - buffer));
    } else {
        static_assert(std::is_same_v<Value, void>,
                      "value has no conversion to string; declare string operator as()");
    }
}
template <class T, class E> struct Result {
    std::optional<T> value;
    std::optional<E> error;
    Result(T x) : value(std::move(x)) {}
    static Result failure(E e) {
        Result r;
        r.error.emplace(std::move(e));
        return r;
    }

  private:
    Result() = default;
};
template <class T, class E> struct Result<T &, E> {
    std::optional<std::reference_wrapper<T>> value;
    std::optional<E> error;
    Result(T &object) : value(std::ref(object)) {}
    static Result failure(E failure) {
        Result result;
        result.error.emplace(std::move(failure));
        return result;
    }

  private:
    Result() = default;
};
template <class T> Vector<T> clone(const Vector<T> &);
template <class T, std::size_t N> Array<T, N> clone(const Array<T, N> &);
template <class T> std::optional<T> clone(const std::optional<T> &);
template <class... T> std::tuple<T...> clone(const std::tuple<T...> &);
template <class K, class V> Map<K, V> clone(const Map<K, V> &);
template <class T> Vector<T> clone(const Vector<T> &x) {
    Vector<T> copy;
    for (const auto &value : x)
        copy.push(clone(value));
    return copy;
}
template <class T, std::size_t N> Array<T, N> clone(const Array<T, N> &x) {
    Array<T, N> copy;
    for (std::size_t i = 0; i < N; ++i)
        copy[i] = clone(x[i]);
    return copy;
}
template <class T> std::optional<T> clone(const std::optional<T> &x) {
    if (x)
        return clone(*x);
    return std::nullopt;
}
template <class... T> std::tuple<T...> clone(const std::tuple<T...> &x) {
    return std::apply([](const auto &...values) { return std::tuple<T...>(clone(values)...); }, x);
}
template <class K, class V> Map<K, V> clone(const Map<K, V> &x) {
    Map<K, V> copy;
    for (const auto &[k, v] : x)
        copy[clone(k)] = clone(v);
    return copy;
}
template <class U, class Tuple> struct TupleTarget;
template <class U, class... A>
struct TupleTarget<U, std::tuple<A...>> : std::bool_constant<std::is_constructible_v<U, A...>> {};
template <class U, class... A>
struct TupleTarget<Owner<U>, std::tuple<A...>> : std::bool_constant<std::is_constructible_v<U, A...>> {};
template <class T> struct TargetTuple {
    T value;
    template <class U>
        requires TupleTarget<U, T>::value
    operator U() && {
        return std::apply(
            [](auto &&...args) {
                if constexpr (requires { U::make(std::forward<decltype(args)>(args)...); })
                    return U::make(std::forward<decltype(args)>(args)...);
                else
                    return U(std::forward<decltype(args)>(args)...);
            },
            std::move(value));
    }
};
template <class... T> auto target_tuple(T &&...args) {
    return TargetTuple<std::tuple<std::decay_t<T>...>>{
        std::tuple<std::decay_t<T>...>(std::forward<T>(args)...)};
}
} // namespace less_rt
