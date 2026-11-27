#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// An OpenGL 3.3 core context of a thread's own with nothing on screen, for
// projectM (milkdrop.h), which draws with OpenGL whatever renderer band3 runs:
// EGL on Linux (Mesa's surfaceless platform where it has one, else the
// default display, with a small pbuffer), WGL with a hidden window on
// Windows. It draws into a framebuffer of its own, read back as RGBA. EGL and
// OpenGL are opened at run time, so band3 builds and starts without them.
// Not on macOS yet.

namespace band3::video {

class OffscreenGl {
public:
    OffscreenGl();
    ~OffscreenGl();
    OffscreenGl(const OffscreenGl&) = delete;
    OffscreenGl& operator=(const OffscreenGl&) = delete;

    // makes the context, current on the calling thread; false with why
    bool Create(std::string& error);

    // a framebuffer of w x h to draw into, made again when the size changes.
    // With `own_surface`, the context's own surface (the pbuffer) is made
    // that size too and drawn into instead (for projectM 4.1, which draws to
    // it): Framebuffer() is then 0. False with why.
    bool Size(int w, int h, bool own_surface, std::string& error);
    uint32_t Framebuffer() const;

    // the framebuffer's pixels, RGBA, bottom row first (OpenGL's order)
    bool Read(std::vector<uint8_t>& rgba);

    // "EGL (surfaceless): llvmpipe (LLVM 19...)", for the log
    std::string Describe() const;

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

}
