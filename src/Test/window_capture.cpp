#include "window_capture.h"

#include "window_capture_pixels.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>

namespace band3::test {

#ifdef _WIN32

namespace {

HWND GameWindowHandle() {
    int count = 0;
    SDL_Window** windows = SDL_GetWindows(&count);
    SDL_Window* window = windows && count > 0 ? windows[0] : nullptr;
    SDL_free(windows);
    if (!window) return nullptr;
    return static_cast<HWND>(
        SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
}

}  // namespace

std::string CaptureGameWindow(std::vector<uint32_t>& rgba, uint32_t& width, uint32_t& height) {
    const HWND hwnd = GameWindowHandle();
    if (!hwnd) return "no window to capture";
    if (IsIconic(hwnd)) return "the window is minimized (window offscreen restores it)";
    RECT client{};
    if (!GetClientRect(hwnd, &client) || client.right <= 0 || client.bottom <= 0) {
        return "the window has no client area";
    }
    const int w = client.right, h = client.bottom;
    HDC window_dc = GetDC(hwnd);
    HDC dc = CreateCompatibleDC(window_dc);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;  // top-down
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(window_dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    std::string error;
    if (!bitmap || !bits) {
        error = "couldn't make a bitmap for the capture";
    } else {
        HGDIOBJ old = SelectObject(dc, bitmap);
        // PW_CLIENTONLY | PW_RENDERFULLCONTENT: a flip-model swap chain's picture too
        if (!PrintWindow(hwnd, dc, 0x1 | 0x2)) {
            error = "PrintWindow failed";
        } else {
            GdiFlush();
            rgba = RgbaFromBgra(static_cast<const uint8_t*>(bits), uint32_t(w), uint32_t(h), uint32_t(w) * 4,
                                false);
            width = uint32_t(w);
            height = uint32_t(h);
            if (AllBlack(rgba)) {
                rgba.clear();
                error = "the capture came back all black: nothing is composed to read (a "
                        "disconnected remote session? `query user`), or the window hasn't presented yet";
            }
        }
        SelectObject(dc, old);
    }
    if (bitmap) DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(hwnd, window_dc);
    return error;
}

#else

std::string CaptureGameWindow(std::vector<uint32_t>&, uint32_t&, uint32_t&) {
    return "window capture is Windows-only (rexglue 0.11 port)";
}

#endif

}  // namespace band3::test
