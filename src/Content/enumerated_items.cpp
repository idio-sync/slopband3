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

uint32_t EnumeratedItems::TakeAggregate(uint8_t* out, uint32_t out_size, uint32_t* length) {
    if (length) *length = 0;
    if (item_size_ > out_size) return kEInvalidArg;
    std::memset(out, 0, out_size);
    if (next_ >= count_) return kENoMoreFiles;
    std::memcpy(out, bytes_.data() + next_ * item_size_, item_size_);
    next_++;
    if (length) *length = 1;
    return 0;
}

void ServedEnumerators::Add(uint32_t handle, uint32_t guest_block, std::shared_ptr<EnumeratedItems> items) {
    std::lock_guard lock(mutex_);
    entries_[handle] = Entry{guest_block, std::move(items)};
}

std::shared_ptr<EnumeratedItems> ServedEnumerators::Find(uint32_t handle, uint32_t guest_block) {
    std::lock_guard lock(mutex_);
    const auto it = entries_.find(handle);
    if (it == entries_.end()) return nullptr;
    if (it->second.guest_block != guest_block) {
        entries_.erase(it);
        return nullptr;
    }
    return it->second.items;
}

void ServedEnumerators::Close(uint32_t handle) {
    std::lock_guard lock(mutex_);
    entries_.erase(handle);
}

}  // namespace band3::content
