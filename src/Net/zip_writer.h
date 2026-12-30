#pragma once
#include <string>
#include <vector>

// Writing a small zip in memory (a bug report's, src/bug_report_files.h):
// deflated entries, or stored where that's no smaller, UTF-8 names, no zip64.
// zip_reader.h reads it back.

namespace band3::zip {

struct File {
    std::string name;  // forward slashes
    std::string data;
};

// the zip's bytes; its entries carry the time it's made at
std::string Write(const std::vector<File>& files);

}
