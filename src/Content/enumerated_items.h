#pragma once
// The items of a content enumerator band3 serves itself on rexglue v0.11
// (content_hooks.cpp): the SDK made the enumerator, band3 read its items out
// and added its own (live packages, another profile's content), and band3's
// XamEnumerate hands them out the way v0.11's StaticItemList::Write does: up
// to a call's worth at a time, then X_ERROR_NO_MORE_FILES. No SDK here, so the
// unit tests check it.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace band3::content {

class EnumeratedItems {
public:
    static constexpr uint32_t kNoMoreFiles = 0x12;  // X_ERROR_NO_MORE_FILES

    // items of item_size bytes, per_enumerate a call (0 is taken as 1)
    EnumeratedItems(size_t item_size, size_t per_enumerate);

    void Append(const void* item);
    size_t count() const { return count_; }
    size_t item_size() const { return item_size_; }
    size_t per_enumerate() const { return per_enumerate_; }

    // Copies the next items, up to a call's worth, to `out` and says how many
    // in `written`: 0 (X_ERROR_SUCCESS), or kNoMoreFiles with `written` left
    // alone when none are left.
    uint32_t Take(uint8_t* out, uint32_t* written);

private:
    size_t item_size_;
    size_t per_enumerate_;
    size_t count_ = 0;
    size_t next_ = 0;
    std::vector<uint8_t> bytes_;
};

}  // namespace band3::content
