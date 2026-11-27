#include "src/Video/gl_offscreen.h"

#include <cstring>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#elif !defined(__APPLE__)
#include <dlfcn.h>
#endif

namespace band3::video {

namespace {

// OpenGL's, as its headers have them
using GLenum = unsigned int;
using GLuint = unsigned int;
using GLint = int;
using GLsizei = int;
constexpr GLenum kTexture2D = 0x0DE1, kRgba = 0x1908, kRgba8 = 0x8058, kUnsignedByte = 0x1401;
constexpr GLenum kTextureMinFilter = 0x2801, kTextureMagFilter = 0x2800, kLinear = 0x2601;
constexpr GLenum kFramebuffer = 0x8D40, kReadFramebuffer = 0x8CA8, kColorAttachment0 = 0x8CE0;
constexpr GLenum kFramebufferComplete = 0x8CD5, kPackAlignment = 0x0D05;
constexpr GLenum kVendor = 0x1F00, kRenderer = 0x1F01, kVersion = 0x1F02;

#if defined(_WIN32)
#define BAND3_GL_CALL __stdcall
#else
#define BAND3_GL_CALL
#endif

struct Gl {
    void(BAND3_GL_CALL* GenFramebuffers)(GLsizei, GLuint*) = nullptr;
    void(BAND3_GL_CALL* DeleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
    void(BAND3_GL_CALL* BindFramebuffer)(GLenum, GLuint) = nullptr;
    void(BAND3_GL_CALL* FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
    GLenum(BAND3_GL_CALL* CheckFramebufferStatus)(GLenum) = nullptr;
    void(BAND3_GL_CALL* GenTextures)(GLsizei, GLuint*) = nullptr;
    void(BAND3_GL_CALL* DeleteTextures)(GLsizei, const GLuint*) = nullptr;
    void(BAND3_GL_CALL* BindTexture)(GLenum, GLuint) = nullptr;
    void(BAND3_GL_CALL* TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum,
                                    const void*) = nullptr;
    void(BAND3_GL_CALL* TexParameteri)(GLenum, GLenum, GLint) = nullptr;
    void(BAND3_GL_CALL* ReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*) = nullptr;
    void(BAND3_GL_CALL* PixelStorei)(GLenum, GLint) = nullptr;
    void(BAND3_GL_CALL* Viewport)(GLint, GLint, GLsizei, GLsizei) = nullptr;
    const unsigned char*(BAND3_GL_CALL* GetString)(GLenum) = nullptr;
    GLenum(BAND3_GL_CALL* GetError)() = nullptr;

    template <typename Resolve>
    bool Load(Resolve resolve, std::string& error) {
#define BAND3_GL_LOAD(name)                                                       \
        name = reinterpret_cast<decltype(name)>(resolve("gl" #name));            \
        if (!name) {                                                              \
            error = "no gl" #name;                                                \
            return false;                                                         \
        }
        BAND3_GL_LOAD(GenFramebuffers)
        BAND3_GL_LOAD(DeleteFramebuffers)
        BAND3_GL_LOAD(BindFramebuffer)
        BAND3_GL_LOAD(FramebufferTexture2D)
        BAND3_GL_LOAD(CheckFramebufferStatus)
        BAND3_GL_LOAD(GenTextures)
        BAND3_GL_LOAD(DeleteTextures)
        BAND3_GL_LOAD(BindTexture)
        BAND3_GL_LOAD(TexImage2D)
        BAND3_GL_LOAD(TexParameteri)
        BAND3_GL_LOAD(ReadPixels)
        BAND3_GL_LOAD(PixelStorei)
        BAND3_GL_LOAD(Viewport)
        BAND3_GL_LOAD(GetString)
        BAND3_GL_LOAD(GetError)
#undef BAND3_GL_LOAD
        return true;
    }
};

}

// what every platform keeps: the GL functions, our framebuffer and its texture
struct OffscreenGl::Impl {
    Gl gl;
    GLuint framebuffer = 0, texture = 0;
    int w = 0, h = 0;
    bool own_surface = false;
    std::string platform;

#if defined(_WIN32)
    HMODULE opengl32 = nullptr;
    HWND window = nullptr;
    HDC dc = nullptr;
    HGLRC context = nullptr;
    using CreateContextFn = HGLRC(WINAPI*)(HDC);
    using DeleteContextFn = BOOL(WINAPI*)(HGLRC);
    using MakeCurrentFn = BOOL(WINAPI*)(HDC, HGLRC);
    using GetProcAddressFn = PROC(WINAPI*)(LPCSTR);
    using CreateContextAttribsFn = HGLRC(WINAPI*)(HDC, HGLRC, const int*);
    CreateContextFn wglCreateContext = nullptr;
    DeleteContextFn wglDeleteContext = nullptr;
    MakeCurrentFn wglMakeCurrent = nullptr;
    GetProcAddressFn wglGetProcAddress = nullptr;

    void* Resolve(const char* name) const {
        void* p = reinterpret_cast<void*>(wglGetProcAddress(name));
        // 1.1's, and some drivers' failures, which aren't null
        const auto v = reinterpret_cast<intptr_t>(p);
        if (v == 0 || v == 1 || v == 2 || v == 3 || v == -1)
            p = reinterpret_cast<void*>(GetProcAddress(opengl32, name));
        return p;
    }

    bool CreatePlatform(std::string& error) {
        opengl32 = LoadLibraryA("opengl32.dll");
        if (!opengl32) {
            error = "no opengl32.dll";
            return false;
        }
        wglCreateContext = reinterpret_cast<CreateContextFn>(GetProcAddress(opengl32, "wglCreateContext"));
        wglDeleteContext = reinterpret_cast<DeleteContextFn>(GetProcAddress(opengl32, "wglDeleteContext"));
        wglMakeCurrent = reinterpret_cast<MakeCurrentFn>(GetProcAddress(opengl32, "wglMakeCurrent"));
        wglGetProcAddress = reinterpret_cast<GetProcAddressFn>(GetProcAddress(opengl32, "wglGetProcAddress"));
        if (!wglCreateContext || !wglDeleteContext || !wglMakeCurrent || !wglGetProcAddress) {
            error = "opengl32.dll without WGL";
            return false;
        }
        // a window that's never shown, for a device context to make the context on
        static const wchar_t kClass[] = L"band3_visualizer_gl";
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_OWNDC;
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kClass;
        RegisterClassExW(&wc);  // fails harmlessly when registered already
        window = CreateWindowExW(0, kClass, L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr,
                                 wc.hInstance, nullptr);
        if (!window) {
            error = "its window couldn't be made";
            return false;
        }
        dc = GetDC(window);
        PIXELFORMATDESCRIPTOR pfd{};
        pfd.nSize = sizeof(pfd);
        pfd.nVersion = 1;
        pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        pfd.iPixelType = PFD_TYPE_RGBA;
        pfd.cColorBits = 32;
        pfd.cAlphaBits = 8;
        pfd.cDepthBits = 24;
        pfd.cStencilBits = 8;
        const int format = ChoosePixelFormat(dc, &pfd);
        if (!format || !SetPixelFormat(dc, format, &pfd)) {
            error = "no OpenGL pixel format";
            return false;
        }
        // an old context first, to ask for a 3.3 core one
        HGLRC legacy = wglCreateContext(dc);
        if (!legacy || !wglMakeCurrent(dc, legacy)) {
            if (legacy) wglDeleteContext(legacy);
            error = "no OpenGL context";
            return false;
        }
        const auto create_attribs =
            reinterpret_cast<CreateContextAttribsFn>(wglGetProcAddress("wglCreateContextAttribsARB"));
        if (!create_attribs) {
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(legacy);
            error = "no wglCreateContextAttribsARB (OpenGL 3.3 needed)";
            return false;
        }
        const int attribs[] = {0x2091, 3,       // WGL_CONTEXT_MAJOR_VERSION_ARB
                               0x2092, 3,       // WGL_CONTEXT_MINOR_VERSION_ARB
                               0x9126, 0x0001,  // WGL_CONTEXT_PROFILE_MASK_ARB: core
                               0};
        context = create_attribs(dc, nullptr, attribs);
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(legacy);
        if (!context || !wglMakeCurrent(dc, context)) {
            error = "no OpenGL 3.3 core context";
            return false;
        }
        platform = "WGL";
        return gl.Load([this](const char* n) { return Resolve(n); }, error);
    }

    bool SizeSurface(int, int, std::string& error) {
        // a hidden window's own surface isn't one to read back
        error = "projectM without projectm_opengl_render_frame_fbo can't draw off screen on Windows";
        return false;
    }

    void DestroyPlatform() {
        if (context) {
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(context);
        }
        if (dc) ReleaseDC(window, dc);
        if (window) DestroyWindow(window);
    }

#elif defined(__APPLE__)
    bool CreatePlatform(std::string& error) {
        error = "not on macOS yet";
        return false;
    }
    bool SizeSurface(int, int, std::string& error) {
        error = "not on macOS yet";
        return false;
    }
    void DestroyPlatform() {}

#else
    // EGL's, as its headers have them
    using EGLDisplay = void*;
    using EGLConfig = void*;
    using EGLContext = void*;
    using EGLSurface = void*;
    using EGLint = int32_t;
    using EGLBoolean = unsigned int;
    static constexpr EGLint kNone = 0x3038, kSurfaceType = 0x3033, kPbufferBit = 0x0001,
                            kRenderableType = 0x3040, kOpenglBit = 0x0008, kRedSize = 0x3024,
                            kGreenSize = 0x3023, kBlueSize = 0x3022, kAlphaSize = 0x3021,
                            kWidth = 0x3057, kHeight = 0x3056, kMajor = 0x3098, kMinor = 0x30FB,
                            kProfileMask = 0x30FD, kCoreBit = 0x0001, kExtensions = 0x3055;
    static constexpr unsigned int kOpenglApi = 0x30A2;
    static constexpr EGLint kPlatformSurfacelessMesa = 0x31DD;

    void* egl = nullptr;
    EGLDisplay display = nullptr;
    EGLConfig config = nullptr;
    EGLContext context = nullptr;
    EGLSurface surface = nullptr;
    void* (*GetProcAddress)(const char*) = nullptr;
    EGLDisplay (*GetDisplay)(void*) = nullptr;
    EGLBoolean (*Initialize)(EGLDisplay, EGLint*, EGLint*) = nullptr;
    EGLBoolean (*Terminate)(EGLDisplay) = nullptr;
    EGLBoolean (*BindAPI)(unsigned int) = nullptr;
    EGLBoolean (*ChooseConfig)(EGLDisplay, const EGLint*, EGLConfig*, EGLint, EGLint*) = nullptr;
    EGLContext (*CreateContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint*) = nullptr;
    EGLBoolean (*DestroyContext)(EGLDisplay, EGLContext) = nullptr;
    EGLSurface (*CreatePbufferSurface)(EGLDisplay, EGLConfig, const EGLint*) = nullptr;
    EGLBoolean (*DestroySurface)(EGLDisplay, EGLSurface) = nullptr;
    EGLBoolean (*MakeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext) = nullptr;
    const char* (*QueryString)(EGLDisplay, EGLint) = nullptr;

    // the surfaceless platform's display where Mesa has it (no window system
    // at all), else the default one
    EGLDisplay OpenDisplay() {
        const char* client = QueryString(nullptr, kExtensions);
        using PlatformDisplayFn = EGLDisplay (*)(unsigned int, void*, const EGLint*);
        const auto platform_display =
            reinterpret_cast<PlatformDisplayFn>(GetProcAddress("eglGetPlatformDisplayEXT"));
        if (client && platform_display &&
            std::string_view(client).find("EGL_MESA_platform_surfaceless") != std::string_view::npos) {
            EGLDisplay d = platform_display(kPlatformSurfacelessMesa, nullptr, nullptr);
            if (d && Initialize(d, nullptr, nullptr)) {
                platform = "EGL (surfaceless)";
                return d;
            }
        }
        EGLDisplay d = GetDisplay(nullptr);
        if (d && Initialize(d, nullptr, nullptr)) {
            platform = "EGL";
            return d;
        }
        return nullptr;
    }

    bool CreatePlatform(std::string& error) {
        egl = dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
        if (!egl) {
            error = "no libEGL.so.1";
            return false;
        }
#define BAND3_EGL_LOAD(name)                                                       \
        name = reinterpret_cast<decltype(name)>(dlsym(egl, "egl" #name));          \
        if (!name) {                                                               \
            error = "no egl" #name;                                                \
            return false;                                                          \
        }
        BAND3_EGL_LOAD(GetProcAddress)
        BAND3_EGL_LOAD(GetDisplay)
        BAND3_EGL_LOAD(Initialize)
        BAND3_EGL_LOAD(Terminate)
        BAND3_EGL_LOAD(BindAPI)
        BAND3_EGL_LOAD(ChooseConfig)
        BAND3_EGL_LOAD(CreateContext)
        BAND3_EGL_LOAD(DestroyContext)
        BAND3_EGL_LOAD(CreatePbufferSurface)
        BAND3_EGL_LOAD(DestroySurface)
        BAND3_EGL_LOAD(MakeCurrent)
        BAND3_EGL_LOAD(QueryString)
#undef BAND3_EGL_LOAD
        display = OpenDisplay();
        if (!display) {
            error = "no EGL display";
            return false;
        }
        if (!BindAPI(kOpenglApi)) {
            error = "EGL without desktop OpenGL";
            return false;
        }
        const EGLint config_attribs[] = {kSurfaceType, kPbufferBit, kRenderableType, kOpenglBit,
                                         kRedSize, 8, kGreenSize, 8, kBlueSize, 8, kAlphaSize, 8,
                                         kNone};
        EGLint count = 0;
        if (!ChooseConfig(display, config_attribs, &config, 1, &count) || count < 1) {
            error = "no EGL config for OpenGL off screen";
            return false;
        }
        const EGLint context_attribs[] = {kMajor, 3, kMinor, 3, kProfileMask, kCoreBit, kNone};
        context = CreateContext(display, config, nullptr, context_attribs);
        if (!context) {
            error = "no OpenGL 3.3 core context";
            return false;
        }
        if (!MakeSurface(16, 16)) {
            error = "the context couldn't be made current";
            return false;
        }
        return gl.Load([this](const char* n) { return GetProcAddress(n); }, error);
    }

    // a pbuffer of w x h, current; without one (some drivers), no surface
    bool MakeSurface(int w, int h) {
        MakeCurrent(display, nullptr, nullptr, nullptr);
        if (surface) DestroySurface(display, surface);
        const EGLint attribs[] = {kWidth, w, kHeight, h, kNone};
        surface = CreatePbufferSurface(display, config, attribs);
        return MakeCurrent(display, surface, surface, context) != 0;
    }

    bool SizeSurface(int w, int h, std::string& error) {
        if (!MakeSurface(w, h) || !surface) {
            error = "no pbuffer of that size";
            return false;
        }
        return true;
    }

    void DestroyPlatform() {
        if (!display) return;
        MakeCurrent(display, nullptr, nullptr, nullptr);
        if (surface) DestroySurface(display, surface);
        if (context) DestroyContext(display, context);
        Terminate(display);
    }
#endif

    void DeleteFramebuffer() {
        if (framebuffer) gl.DeleteFramebuffers(1, &framebuffer);
        if (texture) gl.DeleteTextures(1, &texture);
        framebuffer = texture = 0;
    }
};

OffscreenGl::OffscreenGl() : impl_(std::make_unique<Impl>()) {}

OffscreenGl::~OffscreenGl() {
    if (impl_->gl.DeleteFramebuffers) impl_->DeleteFramebuffer();
    impl_->DestroyPlatform();
}

bool OffscreenGl::Create(std::string& error) { return impl_->CreatePlatform(error); }

bool OffscreenGl::Size(int w, int h, bool own_surface, std::string& error) {
    Impl& m = *impl_;
    if (w == m.w && h == m.h && own_surface == m.own_surface) return true;
    m.DeleteFramebuffer();
    m.w = m.h = 0;
    m.own_surface = own_surface;
    if (own_surface) {
        if (!m.SizeSurface(w, h, error)) return false;
    } else {
        m.gl.GenTextures(1, &m.texture);
        m.gl.BindTexture(kTexture2D, m.texture);
        m.gl.TexImage2D(kTexture2D, 0, GLint(kRgba8), w, h, 0, kRgba, kUnsignedByte, nullptr);
        m.gl.TexParameteri(kTexture2D, kTextureMinFilter, GLint(kLinear));
        m.gl.TexParameteri(kTexture2D, kTextureMagFilter, GLint(kLinear));
        m.gl.BindTexture(kTexture2D, 0);
        m.gl.GenFramebuffers(1, &m.framebuffer);
        m.gl.BindFramebuffer(kFramebuffer, m.framebuffer);
        m.gl.FramebufferTexture2D(kFramebuffer, kColorAttachment0, kTexture2D, m.texture, 0);
        const GLenum status = m.gl.CheckFramebufferStatus(kFramebuffer);
        m.gl.BindFramebuffer(kFramebuffer, 0);
        if (status != kFramebufferComplete) {
            m.DeleteFramebuffer();
            error = "its framebuffer isn't complete";
            return false;
        }
    }
    m.w = w;
    m.h = h;
    return true;
}

uint32_t OffscreenGl::Framebuffer() const { return impl_->framebuffer; }

bool OffscreenGl::Read(std::vector<uint8_t>& rgba) {
    Impl& m = *impl_;
    if (m.w <= 0 || m.h <= 0) return false;
    rgba.resize(size_t(m.w) * size_t(m.h) * 4);
    m.gl.BindFramebuffer(kReadFramebuffer, m.framebuffer);
    m.gl.PixelStorei(kPackAlignment, 1);
    m.gl.ReadPixels(0, 0, m.w, m.h, kRgba, kUnsignedByte, rgba.data());
    m.gl.BindFramebuffer(kReadFramebuffer, 0);
    return m.gl.GetError() == 0;
}

std::string OffscreenGl::Describe() const {
    const Impl& m = *impl_;
    std::string out = m.platform;
    if (m.gl.GetString) {
        const auto str = [&m](GLenum e) {
            const unsigned char* s = m.gl.GetString(e);
            return s ? std::string(reinterpret_cast<const char*>(s)) : std::string("?");
        };
        out += ": " + str(kRenderer) + " (" + str(kVendor) + ", OpenGL " + str(kVersion) + ")";
    }
    return out;
}

}
