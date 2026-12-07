#pragma once
// Native I/O boundary for std.console. Unicode semantics live in std/unicode.les.
#include "less_runtime.hpp"
#include <algorithm>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace less_rt::console_detail {
inline void append_utf8(std::string &out, std::uint32_t value) {
    if (value < 0x80)
        out.push_back(static_cast<char>(value));
    else if (value < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (value >> 6)));
        out.push_back(static_cast<char>(0x80 | (value & 63)));
    } else if (value < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (value >> 12)));
        out.push_back(static_cast<char>(0x80 | ((value >> 6) & 63)));
        out.push_back(static_cast<char>(0x80 | (value & 63)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (value >> 18)));
        out.push_back(static_cast<char>(0x80 | ((value >> 12) & 63)));
        out.push_back(static_cast<char>(0x80 | ((value >> 6) & 63)));
        out.push_back(static_cast<char>(0x80 | (value & 63)));
    }
}
struct InputState {
    bool ended = false, error = false;
#ifdef _WIN32
    HANDLE handle = nullptr;
    std::string pending;
    std::size_t offset = 0;
    std::uint32_t high = 0;

    void accept_utf16(const wchar_t *units, std::size_t count) {
        for (std::size_t i = 0; i < count; ++i) {
            auto unit = static_cast<std::uint32_t>(units[i]);
            if (high) {
                if (unit >= 0xDC00 && unit <= 0xDFFF) {
                    append_utf8(pending, 0x10000 + ((high - 0xD800) << 10) + unit - 0xDC00);
                    high = 0;
                    continue;
                }
                append_utf8(pending, 0xFFFD);
                high = 0;
            }
            if (unit >= 0xD800 && unit <= 0xDBFF)
                high = unit;
            else
                append_utf8(pending, unit >= 0xDC00 && unit <= 0xDFFF ? 0xFFFD : unit);
        }
    }
#endif
};
inline InputState &input() {
    static InputState state;
    return state;
}
} // namespace less_rt::console_detail

namespace less_game::console {
inline std::int32_t ls_writeUtf8(const std::uint8_t *data, std::uintptr_t length) {
    if (!data && length)
        return 0;
    if (std::fflush(stdout) == EOF)
        return 0;
#ifdef _WIN32
    HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!handle || handle == INVALID_HANDLE_VALUE)
        return 0;
    DWORD mode = 0;
    bool console = GetConsoleMode(handle, &mode) != 0;
    std::size_t offset = 0;
    while (offset < length) {
        std::size_t count = std::min<std::size_t>(length - offset, 16384);
        if (console) {
            // Never split a UTF-8 sequence at a buffer boundary.
            if (offset + count < length)
                while (count && (data[offset + count] & 0xC0) == 0x80)
                    --count;
            if (!count)
                return 0;
            auto bytes = reinterpret_cast<const char *>(data + offset);
            int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, static_cast<int>(count),
                                            nullptr, 0);
            if (!units)
                return 0;
            std::vector<wchar_t> wide(static_cast<std::size_t>(units));
            if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, static_cast<int>(count),
                                    wide.data(), units) != units)
                return 0;
            std::size_t position = 0;
            while (position < wide.size()) {
                DWORD written = 0;
                if (!WriteConsoleW(handle, wide.data() + position, static_cast<DWORD>(wide.size() - position),
                                   &written, nullptr) ||
                    !written)
                    return 0;
                position += written;
            }
        } else {
            DWORD written = 0;
            if (!WriteFile(handle, data + offset, static_cast<DWORD>(count), &written, nullptr) || !written)
                return 0;
            count = written;
        }
        offset += count;
    }
#else
    std::size_t offset = 0;
    while (offset < length) {
        auto written = std::fwrite(data + offset, 1, length - offset, stdout);
        if (!written)
            return 0;
        offset += written;
    }
    if (std::fflush(stdout) == EOF)
        return 0;
#endif
    return 1;
}

inline std::int32_t ls_readByte() {
    using namespace less_rt::console_detail;
    auto &state = input();
#ifdef _WIN32
    HANDLE handle = GetStdHandle(STD_INPUT_HANDLE);
    if (state.handle != handle) {
        state = InputState{};
        state.handle = handle;
    }
    if (state.offset < state.pending.size())
        return static_cast<unsigned char>(state.pending[state.offset++]);
    if (state.ended)
        return state.error ? -2 : -1;
    if (!handle || handle == INVALID_HANDLE_VALUE) {
        state.ended = state.error = true;
        return -2;
    }
    DWORD mode = 0;
    if (GetConsoleMode(handle, &mode)) {
        state.pending.clear();
        state.offset = 0;
        while (state.pending.empty() && !state.ended) {
            wchar_t buffer[256];
            DWORD count = 0;
            if (!ReadConsoleW(handle, buffer, 256, &count, nullptr)) {
                state.error = GetLastError() != ERROR_HANDLE_EOF;
                state.ended = true;
            } else if (!count)
                state.ended = true;
            else
                state.accept_utf16(buffer, count);
            if (state.ended && state.high) {
                append_utf8(state.pending, 0xFFFD);
                state.high = 0;
            }
        }
        if (state.pending.empty())
            return state.error ? -2 : -1;
        return static_cast<unsigned char>(state.pending[state.offset++]);
    }
    char buffer[4096];
    DWORD count = 0;
    if (!ReadFile(handle, buffer, sizeof(buffer), &count, nullptr)) {
        DWORD error = GetLastError();
        state.error = error != ERROR_BROKEN_PIPE && error != ERROR_HANDLE_EOF;
        state.ended = true;
        return state.error ? -2 : -1;
    }
    if (!count) {
        state.ended = true;
        return -1;
    }
    state.pending.assign(buffer, count);
    state.offset = 1;
    return static_cast<unsigned char>(state.pending[0]);
#else
    int byte = std::getchar();
    if (byte == EOF) {
        state.ended = true;
        state.error = std::ferror(stdin) != 0;
        return state.error ? -2 : -1;
    }
    return byte;
#endif
}
inline std::int32_t ls_eof() {
    const auto &state = less_rt::console_detail::input();
    return state.ended && !state.error;
}
inline std::int32_t ls_inputError() {
    return less_rt::console_detail::input().error;
}
} // namespace less_game::console
