// The music's reads of its files, handed to a thread that reads on ahead of
// them (src/Audio/music_readahead.h says why).
//
// VorbisReader::Poll, on the game's main thread, is where a mogg is read from:
// itself through the file's ReadAsync, and, for one in the disc's archives,
// through BlockMgr::Poll, which reads the archive's next wanted block. Both
// end in XAPI's ReadFile, so a ReadFile during VorbisReader::Poll is the
// music's, or at worst another archive read the music's Poll got to.

#include <rex/filesystem/file.h>
#include <rex/filesystem/file_system.h>
#include <rex/kernel/object/file_object.h>
#include <rex/logging/logger.h>
#include <rex/platform/thread.h>
#include <rex/ppc/hook.h>
#include <rex/types.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "generated/band3_init.h"
#include "src/Audio/music_readahead.h"
#include "src/sdk_compat/kernel.h"
#include "src/settings.h"

extern "C" void __imp__VorbisReader__Poll(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__rex_sub_8283FC58(PPCContext& ctx, uint8_t* base);

namespace {

namespace fs = rex::filesystem;
using band3::audio::ReadAheadPlan;

// OVERLAPPED: {Internal, InternalHigh, Offset, OffsetHigh, hEvent}
constexpr uint32_t kOverlapped_Offset = 8, kOverlapped_OffsetHigh = 12;

class Reader {
public:
    ~Reader() { Stop(); }

    void Ask(fs::IFileSystem& files, std::string path, ReadAheadPlan::Range range) {
        std::lock_guard lock(mutex_);
        if (stop_) return;
        // far behind (a drive slower than the music): the oldest are of no use
        if (asked_.size() >= kMostAsked) asked_.pop_front();
        asked_.push_back({&files, std::move(path), range});
        if (!thread_.joinable()) thread_ = std::thread([this] { Run(); });
        wake_.notify_one();
    }

    void Stop() {
        {
            std::lock_guard lock(mutex_);
            stop_ = true;
        }
        wake_.notify_one();
        if (thread_.joinable()) thread_.join();
    }

private:
    static constexpr size_t kMostAsked = 8;
    static constexpr uint64_t kPiece = 256 << 10;

    struct Asked {
        fs::IFileSystem* files;
        std::string path;
        ReadAheadPlan::Range range;
    };

    void Run() {
        rex::platform::SetCurrentThreadName("music ahead");
        std::vector<uint8_t> scratch(kPiece);
        std::unique_lock lock(mutex_);
        for (;;) {
            wake_.wait(lock, [this] { return stop_ || !asked_.empty(); });
            if (stop_) return;
            const Asked next = std::move(asked_.front());
            asked_.pop_front();
            lock.unlock();
            ReadOne(next, scratch);
            lock.lock();
        }
    }

    // Opened for each range and closed after it, so a package can be replaced
    // or removed as ever once its song is done.
    void ReadOne(const Asked& asked, std::vector<uint8_t>& scratch) {
        fs::OpenOptions options;
        options.require_file = true;
        auto opened = asked.files->Open(asked.path, options);
        if (!opened || !opened->file) {
            if (!said_) REXLOG_WARN("music read-ahead: can't open {}", asked.path);
            said_ = true;
            return;
        }
        for (uint64_t at = asked.range.begin; at < asked.range.end;) {
            const uint64_t size = std::min<uint64_t>(kPiece, asked.range.end - at);
            const auto got = opened->file->Read(std::span(scratch.data(), size_t(size)), at);
            if (!got || !*got) return;  // the file's end
            at += *got;
            std::lock_guard lock(mutex_);
            if (stop_) return;
        }
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Asked> asked_;
    std::thread thread_;
    bool stop_ = false;
    bool said_ = false;  // the reader's thread only
};

Reader& TheReader() {
    static Reader reader;
    return reader;
}

thread_local int t_music_polls = 0;  // in VorbisReader::Poll

// before the read itself, so a drive asleep starts waking for both
void NoteRead(uint8_t* base, uint32_t handle, uint32_t size, uint32_t overlapped) {
    rex::kernel::TitleRuntime* runtime = band3::sdk::Runtime();
    if (!runtime) return;
    const auto pin = runtime->GetObjectTable().Get<rex::kernel::FileObject>(handle);
    if (!pin) return;
    const uint64_t offset =
        overlapped ? uint64_t(REX_LOAD_U32(overlapped + kOverlapped_OffsetHigh)) << 32 |
                         REX_LOAD_U32(overlapped + kOverlapped_Offset)
                   : pin->GetPosition();
    std::string path = pin->GetAbsolutePath();
    const double now =
        std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    static std::mutex mutex;
    static ReadAheadPlan plan;
    std::optional<ReadAheadPlan::Range> range;
    {
        std::lock_guard lock(mutex);
        range = plan.Read(path, offset, size, now);
    }
    if (range) TheReader().Ask(runtime->GetFileSystem(), std::move(path), *range);
}

}  // namespace

namespace band3::audio {
void StopMusicReadAhead() { TheReader().Stop(); }
}  // namespace band3::audio

extern "C" REX_FUNC(VorbisReader__Poll) {
    t_music_polls++;
    __imp__VorbisReader__Poll(ctx, base);
    t_music_polls--;
}

// ReadFile(handle, buffer, size, size_read, overlapped)
extern "C" REX_FUNC(rex_sub_8283FC58) {
    if (t_music_polls && REXCVAR_GET(music_read_ahead))
        NoteRead(base, ctx.r3.u32, ctx.r5.u32, ctx.r7.u32);
    __imp__rex_sub_8283FC58(ctx, base);
}
