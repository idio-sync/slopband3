#include "song_id_list.h"

#include <charconv>

namespace band3 {

std::string JoinSongIds(const std::vector<int32_t>& ids) {
    std::string out;
    out.reserve(ids.size() * 11);  // ten digits and a comma, as customs' IDs are
    char digits[12];               // -2147483648
    for (const int32_t id : ids) {
        if (!out.empty()) out += ',';
        out.append(digits, std::to_chars(digits, digits + sizeof digits, id).ptr);
    }
    return out;
}

}  // namespace band3
