#pragma once
#include "less_runtime.hpp"
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
// clang-format off
#include <windows.h>
#include <windowsx.h>
#include <winhttp.h>
#include <shellapi.h>
#include <mmsystem.h>
// clang-format on
#endif
namespace less_game {
using less_rt::String;
#ifdef _WIN32
inline std::wstring wide(const String &s);
#endif
inline std::filesystem::path pathOf(const String &s) {
#ifdef _WIN32
    return std::filesystem::path(wide(s));
#else
    auto &b = s.bytes();
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(b.data()), b.size()));
#endif
}
inline String pathText(const std::filesystem::path &path) {
    auto s = path.u8string();
    return String(std::string(reinterpret_cast<const char *>(s.data()), s.size()));
}
#ifdef _WIN32
inline std::wstring wide(const String &s) {
    if (s.bytes().find('\0') != std::string::npos)
        less_rt::panic("embedded NUL in OS string");
    if (s.size() > INT_MAX)
        less_rt::panic("OS string too long");
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.bytes().data(), static_cast<int>(s.size()),
                                nullptr, 0);
    if (!n && s.size())
        less_rt::panic("invalid UTF-8 in OS string");
    std::wstring w(n, L'\0');
    if (n)
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.bytes().data(), static_cast<int>(s.size()),
                            w.data(), n);
    return w;
}
inline String utf8(const std::wstring &w) {
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w.data(), static_cast<int>(w.size()), nullptr,
                                0, nullptr, nullptr);
    std::string s(n, '\0');
    if (n)
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w.data(), static_cast<int>(w.size()), s.data(), n,
                            nullptr, nullptr);
    return String(std::move(s));
}
#endif
namespace streams {
class ls_FileStream {
    std::fstream file;
    bool readable = false, writable = false;
    bool missing = false;

  public:
    ls_FileStream() = default;
    ls_FileStream(const String &path, const String &mode) {
        auto m = mode.bytes();
        auto flags = std::ios::binary;
        if (m == "rb") {
            flags |= std::ios::in;
            readable = true;
        } else if (m == "wb") {
            flags |= std::ios::out | std::ios::trunc;
            writable = true;
        } else if (m == "ab") {
            flags |= std::ios::out | std::ios::app;
            writable = true;
        } else if (m == "r+b") {
            flags |= std::ios::in | std::ios::out;
            readable = writable = true;
        } else
            less_rt::panic("unknown file mode; use rb, wb, ab or r+b");
        const auto filename = pathOf(path);
        errno = 0;
        file.open(filename, flags);
        missing = !file.is_open() && errno == ENOENT;
    }
    ls_FileStream(ls_FileStream &&) = default;
    ls_FileStream &operator=(ls_FileStream &&) = default;
    ls_FileStream(const ls_FileStream &) = delete;
    bool ls_isOpen() const {
        return file.is_open();
    }
    bool ls_openMissing() const {
        return missing;
    }
    bool ls_good() const {
        return file.good() && file.is_open();
    }
    bool ls_eof() const {
        return file.eof() && !file.bad();
    }
    String ls_read(std::size_t count) {
        if (!readable || !file.is_open())
            return String();
        if (count > 64 * 1024 * 1024)
            less_rt::panic("read exceeds 64 MiB; read in chunks");
        std::string bytes(count, '\0');
        file.read(bytes.data(), static_cast<std::streamsize>(count));
        bytes.resize(static_cast<std::size_t>(file.gcount()));
        return String(std::move(bytes));
    }
    std::size_t ls_write(const String &value) {
        if (!writable || !file.is_open() || value.size() > static_cast<std::size_t>(PTRDIFF_MAX))
            return 0;
        file.write(value.bytes().data(), static_cast<std::streamsize>(value.size()));
        return file.good() ? value.size() : 0;
    }
    bool ls_seek(std::int64_t offset, int origin = 0) {
        if (origin < 0 || origin > 2 || !file.is_open())
            return false;
        auto direction = origin == 0 ? std::ios::beg : origin == 1 ? std::ios::cur : std::ios::end;
        file.clear();
        if (readable)
            file.seekg(offset, direction);
        else if (writable)
            file.seekp(offset, direction);
        return file.good();
    }
    std::int64_t ls_tell() {
        if (!file.is_open())
            return -1;
        auto p = readable ? file.tellg() : file.tellp();
        return p == std::streampos(-1) ? -1 : static_cast<std::int64_t>(p);
    }
    bool ls_flush() {
        if (!file.is_open())
            return false;
        file.flush();
        return file.good();
    }
    void ls_close() {
        if (file.is_open())
            file.close();
    }
};
} // namespace streams
namespace io {
inline bool ls_exists(const String &path) {
    std::error_code ec;
    return std::filesystem::exists(pathOf(path), ec);
}
inline bool ls_isDirectory(const String &path) {
    std::error_code ec;
    return std::filesystem::is_directory(pathOf(path), ec);
}
inline bool ls_createDirectories(const String &path) {
    std::error_code ec;
    std::filesystem::create_directories(pathOf(path), ec);
    return !ec;
}
inline bool ls_remove(const String &path) {
    std::error_code ec;
    return std::filesystem::remove(pathOf(path), ec) && !ec;
}
inline std::int64_t ls_fileSize(const String &path) {
    std::error_code ec;
    auto n = std::filesystem::file_size(pathOf(path), ec);
    return ec || n > INT64_MAX ? -1 : static_cast<std::int64_t>(n);
}
inline less_rt::Vector<String> ls_listDirectory(const String &path) {
    std::error_code ec;
    less_rt::Vector<String> result;
    auto it = std::filesystem::directory_iterator(pathOf(path), ec),
         end = std::filesystem::directory_iterator();
    while (!ec && it != end) {
        result.push(pathText(it->path()));
        it.increment(ec);
    }
    return result;
}
inline bool ls_rename(const String &from, const String &to) {
    std::error_code ec;
    std::filesystem::rename(pathOf(from), pathOf(to), ec);
    return !ec;
}
} // namespace io
namespace system {
inline String ls_platform() {
    return String("windows", 7);
}
inline std::uint32_t ls_cpuCount() {
    return std::thread::hardware_concurrency();
}
inline String ls_currentDirectory() {
    std::error_code ec;
    auto p = std::filesystem::current_path(ec);
    return ec ? String() : pathText(p);
}
inline bool ls_setCurrentDirectory(const String &path) {
    std::error_code ec;
    std::filesystem::current_path(pathOf(path), ec);
    return !ec;
}
inline void ls_exit(int code) {
    std::exit(code);
}
#ifdef _WIN32
inline std::uint32_t ls_processId() {
    return GetCurrentProcessId();
}
inline std::optional<String> ls_environment(const String &key) {
    auto name = wide(key);
    SetLastError(0);
    DWORD n = GetEnvironmentVariableW(name.c_str(), nullptr, 0);
    if (!n) {
        if (GetLastError() == ERROR_ENVVAR_NOT_FOUND)
            return {};
        return String();
    }
    std::wstring value(n, L'\0');
    DWORD count = GetEnvironmentVariableW(name.c_str(), value.data(), n);
    if (count >= n)
        return {};
    value.resize(count);
    return utf8(value);
}
inline less_rt::Vector<String> ls_arguments() {
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    less_rt::Vector<String> result;
    if (args) {
        for (int i = 0; i < count; ++i)
            result.push(utf8(args[i]));
        LocalFree(args);
    }
    return result;
}
#endif
} // namespace system
#ifdef _WIN32
namespace window {
struct ls_Window {
    struct Impl {
        HWND handle = nullptr;
        HDC buffer = nullptr;
        HBITMAP bitmap = nullptr;
        HGDIOBJ previous = nullptr;
        int width = 0, height = 0, mouseX = 0, mouseY = 0;
        bool open = true;
        bool captured = false;
        int mouseDX = 0, mouseDY = 0;
        inline static Impl *captureOwner = nullptr;
        // Raw input supplies unbounded relative motion; the cursor is only hidden
        // while this focused window owns capture. Every release path balances it.
        void releaseMouse() {
            if (!captured)
                return;
            captured = false;
            if (captureOwner == this) {
                RAWINPUTDEVICE device{1, 2, RIDEV_REMOVE, nullptr};
                RegisterRawInputDevices(&device, 1, sizeof(device));
                ClipCursor(nullptr);
                ShowCursor(TRUE);
                captureOwner = nullptr;
            }
        }
        void clipMouse() {
            if (!captured || !handle)
                return;
            RECT area{};
            GetClientRect(handle, &area);
            MapWindowPoints(handle, nullptr, reinterpret_cast<POINT *>(&area), 2);
            ClipCursor(&area);
        }
        bool captureMouse() {
            if (!handle || GetForegroundWindow() != handle)
                return false;
            if (captured)
                return true;
            if (captureOwner)
                captureOwner->releaseMouse();
            RAWINPUTDEVICE device{1, 2, 0, handle};
            if (!RegisterRawInputDevices(&device, 1, sizeof(device)))
                return false;
            captureOwner = this;
            captured = true;
            mouseDX = mouseDY = 0;
            ShowCursor(FALSE);
            clipMouse();
            return true;
        }
        bool keys[256]{}, pressed[256]{}, released[256]{};
        void resize(int w, int h) {
            width = std::max(1, w);
            height = std::max(1, h);
            auto dc = GetDC(handle);
            if (!buffer)
                buffer = CreateCompatibleDC(dc);
            if (bitmap) {
                SelectObject(buffer, previous);
                DeleteObject(bitmap);
            }
            bitmap = CreateCompatibleBitmap(dc, width, height);
            previous = SelectObject(buffer, bitmap);
            ReleaseDC(handle, dc);
            if (!buffer || !bitmap)
                less_rt::panic("window backbuffer allocation failed");
        }
        ~Impl() {
            releaseMouse();
            if (buffer) {
                SelectObject(buffer, previous);
                DeleteObject(bitmap);
                DeleteDC(buffer);
            }
            if (handle)
                DestroyWindow(handle);
        }
        static LRESULT CALLBACK procedure(HWND h, UINT message, WPARAM w, LPARAM l) {
            auto p = reinterpret_cast<Impl *>(GetWindowLongPtrW(h, GWLP_USERDATA));
            if (message == WM_NCCREATE) {
                p = static_cast<Impl *>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
                p->handle = h;
                SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
            }
            if (!p)
                return DefWindowProcW(h, message, w, l);
            switch (message) {
            case WM_CLOSE:
                p->open = false;
                DestroyWindow(h);
                return 0;
            case WM_DESTROY:
                p->releaseMouse();
                p->open = false;
                p->handle = nullptr;
                return 0;
            case WM_SIZE:
                if (LOWORD(l) && HIWORD(l))
                    p->resize(LOWORD(l), HIWORD(l));
                p->clipMouse();
                return 0;
            case WM_MOVE:
                p->clipMouse();
                return 0;
            case WM_INPUT: {
                RAWINPUT input{};
                UINT size = sizeof(input);
                if (p->captured &&
                    GetRawInputData(reinterpret_cast<HRAWINPUT>(l), RID_INPUT, &input, &size,
                                    sizeof(RAWINPUTHEADER)) != UINT(-1) &&
                    input.header.dwType == RIM_TYPEMOUSE &&
                    !(input.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
                    p->mouseDX += input.data.mouse.lLastX;
                    p->mouseDY += input.data.mouse.lLastY;
                }
                // DefWindowProc performs the foreground raw-input cleanup.
                return DefWindowProcW(h, message, w, l);
            }
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN:
                if (w < 256) {
                    if (!p->keys[w])
                        p->pressed[w] = true;
                    p->keys[w] = true;
                }
                return message == WM_SYSKEYDOWN ? DefWindowProcW(h, message, w, l) : 0;
            case WM_KEYUP:
            case WM_SYSKEYUP:
                if (w < 256) {
                    p->released[w] = true;
                    p->keys[w] = false;
                }
                return message == WM_SYSKEYUP ? DefWindowProcW(h, message, w, l) : 0;
            case WM_KILLFOCUS:
                p->releaseMouse();
                for (int i = 0; i < 256; ++i) {
                    p->released[i] = p->keys[i];
                    p->keys[i] = false;
                }
                return 0;
            case WM_MOUSEMOVE:
                p->mouseX = GET_X_LPARAM(l);
                p->mouseY = GET_Y_LPARAM(l);
                return 0;
            case WM_LBUTTONDOWN:
                p->keys[1] = p->pressed[1] = true;
                return 0;
            case WM_LBUTTONUP:
                p->keys[1] = false;
                p->released[1] = true;
                return 0;
            case WM_RBUTTONDOWN:
                p->keys[2] = p->pressed[2] = true;
                return 0;
            case WM_RBUTTONUP:
                p->keys[2] = false;
                p->released[2] = true;
                return 0;
            case WM_ERASEBKGND:
                return 1;
            case WM_PAINT: {
                PAINTSTRUCT paint{};
                auto dc = BeginPaint(h, &paint);
                if (p->buffer)
                    BitBlt(dc, 0, 0, p->width, p->height, p->buffer, 0, 0, SRCCOPY);
                EndPaint(h, &paint);
                return 0;
            }
            }
            return DefWindowProcW(h, message, w, l);
        }
    };
    std::unique_ptr<Impl> impl;
    ls_Window(int width, int height, const String &title, bool visible = true)
        : impl(std::make_unique<Impl>()) {
        if (width < 1 || height < 1 || width > 16384 || height > 16384)
            less_rt::panic("invalid window size");
        static const wchar_t *className = L"LessGameWindow";
        static bool registered = [] {
            WNDCLASSW c{};
            c.lpfnWndProc = Impl::procedure;
            c.hInstance = GetModuleHandleW(nullptr);
            c.lpszClassName = className;
            c.hCursor = LoadCursor(nullptr, IDC_ARROW);
            return RegisterClassW(&c) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
        }();
        if (!registered)
            less_rt::panic("could not register window class");
        RECT r{0, 0, width, height};
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        auto t = wide(title);
        auto h = CreateWindowExW(0, className, t.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                 r.right - r.left, r.bottom - r.top, nullptr, nullptr,
                                 GetModuleHandleW(nullptr), impl.get());
        if (!h)
            less_rt::panic("could not create window");
        impl->resize(width, height);
        if (visible)
            ShowWindow(h, SW_SHOW);
    }
    ls_Window(ls_Window &&) = default;
    ls_Window &operator=(ls_Window &&) = default;
    ls_Window(const ls_Window &) = delete;
    bool ls_isOpen() const {
        return impl && impl->open;
    }
    void ls_close() {
        if (impl && impl->handle)
            DestroyWindow(impl->handle);
    }
    void ls_poll() {
        if (!impl)
            less_rt::panic("moved window");
        impl->mouseDX = impl->mouseDY = 0;
        std::fill(std::begin(impl->pressed), std::end(impl->pressed), false);
        std::fill(std::begin(impl->released), std::end(impl->released), false);
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    int ls_width() const {
        return impl->width;
    }
    int ls_height() const {
        return impl->height;
    }
    int ls_mouseX() const {
        return impl->mouseX;
    }
    int ls_mouseY() const {
        return impl->mouseY;
    }
    bool ls_hasFocus() const {
        return impl && impl->handle && GetForegroundWindow() == impl->handle;
    }
    bool ls_isMouseCaptured() const {
        return impl && impl->captured;
    }
    bool ls_captureMouse(bool enabled) {
        if (!impl)
            return false;
        if (!enabled) {
            impl->releaseMouse();
            return true;
        }
        return impl->captureMouse();
    }
    int ls_mouseDeltaX() const {
        return impl->mouseDX;
    }
    int ls_mouseDeltaY() const {
        return impl->mouseDY;
    }
    // Transfer a complete RGB framebuffer in one native call. The game owns all
    // rasterization; this adapter only performs a clipped nearest-neighbor blit.
    void ls_blit(const less_rt::Vector<std::uint32_t> &pixels, int sourceWidth, int sourceHeight, int x,
                 int y, int width, int height) {
        if (sourceWidth < 1 || sourceHeight < 1 || sourceWidth > 16384 || sourceHeight > 16384 ||
            pixels.size() < std::size_t(sourceWidth) * std::size_t(sourceHeight))
            less_rt::panic("invalid framebuffer dimensions");
        if (width <= 0 || height <= 0)
            return;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = sourceWidth;
        info.bmiHeader.biHeight = -sourceHeight;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        SetStretchBltMode(impl->buffer, COLORONCOLOR);
        StretchDIBits(impl->buffer, x, y, width, height, 0, 0, sourceWidth, sourceHeight, pixels.data(),
                      &info, DIB_RGB_COLORS, SRCCOPY);
    }
    bool ls_keyDown(int key) const {
        return key >= 0 && key < 256 && impl->keys[key];
    }
    bool ls_keyPressed(int key) const {
        return key >= 0 && key < 256 && impl->pressed[key];
    }
    bool ls_keyReleased(int key) const {
        return key >= 0 && key < 256 && impl->released[key];
    }
    static COLORREF color(int r, int g, int b) {
        return RGB(std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255));
    }
    void ls_rect(int x, int y, int w, int h, int r, int g, int b) {
        RECT region{x, y, x + w, y + h};
        auto brush = CreateSolidBrush(color(r, g, b));
        FillRect(impl->buffer, &region, brush);
        DeleteObject(brush);
    }
    void ls_clear(int r, int g, int b) {
        ls_rect(0, 0, impl->width, impl->height, r, g, b);
    }
    void ls_circle(int x, int y, int radius, int r, int g, int b) {
        if (radius < 0)
            return;
        auto brush = CreateSolidBrush(color(r, g, b));
        auto old = SelectObject(impl->buffer, brush);
        auto pen = SelectObject(impl->buffer, GetStockObject(NULL_PEN));
        Ellipse(impl->buffer, x - radius, y - radius, x + radius, y + radius);
        SelectObject(impl->buffer, pen);
        SelectObject(impl->buffer, old);
        DeleteObject(brush);
    }
    void ls_line(int x1, int y1, int x2, int y2, int r, int g, int b) {
        auto pen = CreatePen(PS_SOLID, 1, color(r, g, b));
        auto old = SelectObject(impl->buffer, pen);
        MoveToEx(impl->buffer, x1, y1, nullptr);
        LineTo(impl->buffer, x2, y2);
        SelectObject(impl->buffer, old);
        DeleteObject(pen);
    }
    void ls_text(int x, int y, const String &text, int r, int g, int b) {
        auto value = wide(text);
        SetBkMode(impl->buffer, TRANSPARENT);
        SetTextColor(impl->buffer, color(r, g, b));
        TextOutW(impl->buffer, x, y, value.c_str(), static_cast<int>(value.size()));
    }
    std::uint32_t ls_pixel(int x, int y) const {
        if (x < 0 || y < 0 || x >= impl->width || y >= impl->height)
            less_rt::panic("pixel outside window");
        auto c = GetPixel(impl->buffer, x, y);
        return (std::uint32_t(GetRValue(c)) << 16) | (std::uint32_t(GetGValue(c)) << 8) | GetBValue(c);
    }
    void ls_present() {
        if (impl->handle) {
            auto dc = GetDC(impl->handle);
            BitBlt(dc, 0, 0, impl->width, impl->height, impl->buffer, 0, 0, SRCCOPY);
            ReleaseDC(impl->handle, dc);
        }
    }
};
} // namespace window
#endif
} // namespace less_game

// Narrow target adapter used by std.internal.platform. Public policies are Less.
namespace less_game::platform {
using ls_NativeWindow = window::ls_Window;
using ls_NativeFile = streams::ls_FileStream;
inline String ls_platformName() {
    return system::ls_platform();
}
inline std::uint32_t ls_processors() {
    return system::ls_cpuCount();
}
inline std::uint32_t ls_pid() {
    return system::ls_processId();
}
inline String ls_workingDirectory() {
    return system::ls_currentDirectory();
}
inline bool ls_changeDirectory(const String &p) {
    return system::ls_setCurrentDirectory(p);
}
inline std::optional<String> ls_getEnvironment(const String &p) {
    return system::ls_environment(p);
}
inline less_rt::Vector<String> ls_commandLine() {
    return system::ls_arguments();
}
inline void ls_terminate(int code) {
    system::ls_exit(code);
}
inline bool ls_fsExists(const String &p) {
    return io::ls_exists(p);
}
inline bool ls_fsDirectory(const String &p) {
    return io::ls_isDirectory(p);
}
inline bool ls_fsCreateDirectories(const String &p) {
    return io::ls_createDirectories(p);
}
inline bool ls_fsRemove(const String &p) {
    return io::ls_remove(p);
}
inline std::int64_t ls_fsSize(const String &p) {
    return io::ls_fileSize(p);
}
inline less_rt::Vector<String> ls_fsList(const String &p) {
    return io::ls_listDirectory(p);
}
inline bool ls_fsRename(const String &a, const String &b) {
    return io::ls_rename(a, b);
}
inline bool ls_audioPlayWav(const String &path, bool loop) {
    const auto file = wide(path);
    if (file.empty() || file.find(L'\0') != std::wstring::npos)
        return false;
    std::error_code error;
    if (!std::filesystem::is_regular_file(std::filesystem::path(file), error))
        return false;
    const DWORD flags = SND_FILENAME | SND_ASYNC | SND_NODEFAULT | (loop ? SND_LOOP : 0);
    return PlaySoundW(file.c_str(), nullptr, flags) != FALSE;
}
inline bool ls_audioStop() {
    return PlaySoundW(nullptr, nullptr, 0) != FALSE;
}
struct ls_NetRequest {
    HINTERNET session = nullptr, connection = nullptr, request = nullptr;
    int code = 0;
    DWORD failure = 0;
    bool done = false;
    ls_NetRequest(const String &method, const String &url, const String &body, int timeout) {
        auto address = wide(url), verb = wide(method);
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = DWORD(-1);
        if (!WinHttpCrackUrl(address.c_str(), DWORD(address.size()), 0, &parts)) {
            failure = GetLastError();
            return;
        }
        if (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS) {
            failure = ERROR_INVALID_PARAMETER;
            return;
        }
        session = WinHttpOpen(L"Less/0.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session) {
            failure = GetLastError();
            return;
        }
        if (!WinHttpSetTimeouts(session, timeout, timeout, timeout, timeout)) {
            failure = GetLastError();
            return;
        }
        std::wstring host(parts.lpszHostName, parts.dwHostNameLength),
            path(parts.lpszUrlPath, parts.dwUrlPathLength);
        if (path.empty())
            path = L"/";
        if (parts.lpszExtraInfo)
            path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
        connection = WinHttpConnect(session, host.c_str(), parts.nPort, 0);
        if (!connection) {
            failure = GetLastError();
            return;
        }
        request = WinHttpOpenRequest(connection, verb.c_str(), path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES,
                                     parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
        if (!request) {
            failure = GetLastError();
            return;
        }
        if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                body.size() ? const_cast<char *>(body.bytes().data())
                                            : WINHTTP_NO_REQUEST_DATA,
                                DWORD(body.size()), DWORD(body.size()), 0) ||
            !WinHttpReceiveResponse(request, nullptr)) {
            failure = GetLastError();
            return;
        }
        DWORD status = 0, length = sizeof(status);
        if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &length, WINHTTP_NO_HEADER_INDEX)) {
            failure = GetLastError();
            return;
        }
        code = int(status);
    }
    ls_NetRequest(const ls_NetRequest &) = delete;
    ls_NetRequest &operator=(const ls_NetRequest &) = delete;
    ~ls_NetRequest() {
        ls_close();
    }
    int ls_status() const {
        return code;
    }
    std::uint32_t ls_error() const {
        return failure;
    }
    bool ls_finished() const {
        return done;
    }
    String ls_read(std::size_t count) {
        if (done || failure || !request)
            return {};
        if (!count || count > 65536)
            less_rt::panic("invalid HTTP read size");
        std::string bytes(count, '\0');
        DWORD read = 0;
        if (!WinHttpReadData(request, bytes.data(), DWORD(count), &read)) {
            failure = GetLastError();
            return {};
        }
        bytes.resize(read);
        if (!read)
            done = true;
        return String(std::move(bytes));
    }
    void ls_close() {
        if (request) {
            WinHttpCloseHandle(request);
            request = nullptr;
        }
        if (connection) {
            WinHttpCloseHandle(connection);
            connection = nullptr;
        }
        if (session) {
            WinHttpCloseHandle(session);
            session = nullptr;
        }
        done = true;
    }
};
} // namespace less_game::platform
