// Checks src/proc_stats.h against /proc text as a Steam Deck's kernel writes
// it (SteamOS 3.9, Linux 7.2; samples from 2026-11-28): a thread's CPU time
// from schedstat, the process's I/O, a status line, a thread's state behind a
// name holding parentheses (band3's "Main XThread (F"), the system call a
// thread waits in, and that what can't be read says so.

#include <doctest/doctest.h>
// doctest prints CommName's string_view with operator<<, which MSVC declares
// in <ostream>
#include <ostream>
#include "src/proc_stats.h"

using namespace band3::proc_stats;

TEST_CASE("schedstat's first number is the thread's nanoseconds on a CPU") {
    CHECK(SchedstatRunNs("43460880412 1953843809 282079\n") == 43460880412);
    CHECK(SchedstatRunNs("") == -1);
    CHECK(SchedstatRunNs("x 1 2") == -1);
}

TEST_CASE("io reads all six counters, and says when one is missing") {
    const Io io = ParseIo(
        "rchar: 17826017\nwchar: 3130945\nsyscr: 62322\nsyscw: 79282\n"
        "read_bytes: 184515584\nwrite_bytes: 7860224\ncancelled_write_bytes: 0\n");
    CHECK(io.ok);
    CHECK(io.rchar == 17826017);
    CHECK(io.wchar == 3130945);
    CHECK(io.syscr == 62322);
    CHECK(io.syscw == 79282);
    CHECK(io.read_bytes == 184515584);
    CHECK(io.write_bytes == 7860224);
    // cancelled_write_bytes isn't write_bytes
    CHECK_FALSE(ParseIo("rchar: 1\nwchar: 2\nsyscr: 3\nsyscw: 4\nread_bytes: 5\n"
                        "cancelled_write_bytes: 6\n")
                    .ok);
    CHECK_FALSE(ParseIo("").ok);
}

TEST_CASE("a status line's kB, by its whole key") {
    const char* status = "Name:\tband3\nVmRSS:\t  297188 kB\nRssAnon:\t  142092 kB\n"
                         "RssAnonX:\t 1 kB\n";
    CHECK(StatusKb(status, "RssAnon") == 142092);
    CHECK(StatusKb(status, "VmRSS") == 297188);
    CHECK(StatusKb(status, "RssFile") == -1);
    // "Rss" is no line's whole key
    CHECK(StatusKb(status, "Rss") == -1);
    // the last line without its newline
    CHECK(StatusKb("VmRSS:\t 12 kB", "VmRSS") == 12);
}

TEST_CASE("a thread's state, after a name that holds parentheses and spaces") {
    CHECK(StatState("3597 (plasmashell) S 1387 3597 3597 0 -1") == 'S');
    CHECK(StatState("4060 (Main XThread (F) D 1 2 3") == 'D');
    CHECK(StatState("12 (a) b) R 1") == 'R');
    CHECK(StatState("") == 0);
    CHECK(StatState("12 (cut") == 0);
    CHECK(StatState("12 (cut)") == 0);
}

TEST_CASE("the system call a thread waits in, or none") {
    CHECK(SyscallNumber("16 0x13 0xc0186444 0x7fffeaaec700 0x0 0x0 0x0 0x7fffeaaec660\n") == 16);
    CHECK(SyscallNumber("230 0x1 0x1 0x7f6416bfe490 0x0 0x0 0x0 0x0 0x0\n") == 230);
    CHECK(SyscallNumber("running\n") == -1);
    CHECK(SyscallNumber("") == -1);
}

TEST_CASE("a thread's name without its newline") {
    CHECK(CommName("band3 GPU sync\n") == "band3 GPU sync");
    CHECK(CommName("Main XThread (F\n") == "Main XThread (F");
    CHECK(CommName("") == "");
}
