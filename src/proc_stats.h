#pragma once

// Readers for the text of Linux's /proc files that a game stall's log and the
// paint watchdog quote (stall_watch.cpp): pure functions over the file's text,
// so tests feed them samples. Each says what it couldn't read rather than
// guessing: -1, 0 or ok = false.

#include <cstdint>
#include <string_view>

#include "src/from_chars.h"

namespace band3::proc_stats {

// the number at the start of `text` (after spaces), or -1
inline int64_t LeadingNumber(std::string_view text) {
    size_t i = 0;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) i++;
    int64_t v = -1;
    const auto r = FromChars(text.data() + i, text.data() + text.size(), v);
    return r.ec == std::errc() && v >= 0 ? v : -1;
}

// /proc/<pid>/task/<tid>/schedstat: "<ns on a CPU> <ns waiting to run>
// <timeslices>"; the first, or -1
inline int64_t SchedstatRunNs(std::string_view text) { return LeadingNumber(text); }

// /proc/<pid>/io. rchar and wchar count every read and write (files, pipes,
// sockets, the GPU's device), as Windows' I/O counters do; read_bytes and
// write_bytes only what reached storage.
struct Io {
    uint64_t rchar = 0, wchar = 0, syscr = 0, syscw = 0, read_bytes = 0, write_bytes = 0;
    bool ok = false;  // all six read
};

inline Io ParseIo(std::string_view text) {
    Io io;
    int found = 0;
    while (!text.empty()) {
        const size_t eol = text.find('\n');
        const std::string_view line = text.substr(0, eol);
        text = eol == std::string_view::npos ? std::string_view() : text.substr(eol + 1);
        const size_t colon = line.find(':');
        if (colon == std::string_view::npos) continue;
        const std::string_view key = line.substr(0, colon);
        const int64_t v = LeadingNumber(line.substr(colon + 1));
        if (v < 0) continue;
        uint64_t* field = key == "rchar"         ? &io.rchar
                          : key == "wchar"       ? &io.wchar
                          : key == "syscr"       ? &io.syscr
                          : key == "syscw"       ? &io.syscw
                          : key == "read_bytes"  ? &io.read_bytes
                          : key == "write_bytes" ? &io.write_bytes
                                                 : nullptr;
        if (field) {
            *field = uint64_t(v);
            found++;
        }
    }
    io.ok = found == 6;
    return io;
}

// a "Key:  <n> kB" line of /proc/<pid>/status (RssAnon, VmRSS...): n, or -1
inline int64_t StatusKb(std::string_view text, std::string_view key) {
    size_t at = 0;
    while (at < text.size()) {
        const size_t eol = text.find('\n', at);
        const std::string_view line =
            text.substr(at, eol == std::string_view::npos ? std::string_view::npos : eol - at);
        if (line.size() > key.size() && line.substr(0, key.size()) == key &&
            line[key.size()] == ':')
            return LeadingNumber(line.substr(key.size() + 1));
        if (eol == std::string_view::npos) break;
        at = eol + 1;
    }
    return -1;
}

// /proc/<pid>/task/<tid>/stat's state letter (R running, S sleeping, D in an
// uninterruptible wait, often a driver's...), after the thread's name in
// parentheses, which may hold spaces and parentheses itself; 0 if unreadable
inline char StatState(std::string_view text) {
    const size_t close = text.rfind(')');
    if (close == std::string_view::npos || close + 2 >= text.size() || text[close + 1] != ' ')
        return 0;
    return text[close + 2];
}

// /proc/<pid>/task/<tid>/syscall: the system call the thread is in, by
// number ("16 0x..." ioctl, "7 ..." poll, "202 ..." futex), or -1 when it
// isn't blocked in one ("running") or the file can't be read
inline int64_t SyscallNumber(std::string_view text) { return LeadingNumber(text); }

// a thread's name from /proc/<pid>/task/<tid>/comm (15 characters at most),
// without its newline
inline std::string_view CommName(std::string_view text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.remove_suffix(1);
    return text;
}

}  // namespace band3::proc_stats
