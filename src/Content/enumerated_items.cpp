#include "enumerated_items.h"

#include <algorithm>
#include <cstring>

namespace band3::content {

EnumeratedItems::EnumeratedItems(size_t item_size, size_t per_enumerate)
    : item_size_(item_size), per_enumerate_(std::max<size_t>(per_enumerate, 1)) {}

void EnumeratedItems::Append(const void* item) {
    const auto* bytes = static_cast<const uint8_t*>(item);
    bytes_.insert(bytes_.end(), bytes, bytes + item_size_);
    count_++;
}

uint32_t EnumeratedItems::Take(uint8_t* out, uint32_t* written) {
    const size_t count = std::min(count_ - next_, per_enumerate_);
    if (!count) return kNoMoreFiles;
    std::memcpy(out, bytes_.data() + next_ * item_size_, count * item_size_);
    next_ += count;
    if (written) *written = static_cast<uint32_t>(count);
    return 0;
}

}  // namespace band3::content
