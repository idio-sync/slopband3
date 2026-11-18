#pragma once
// The items of a content enumerator band3 serves itself on rexglue v0.11
// (content_hooks.cpp): the SDK made the enumerator, band3 read its items out
// and added its own (live packages, another profile's content), and band3's
// XamEnumerate hands them out the way v0.11's StaticItemList::Write does: up
// to a call's worth at a time, then X_ERROR_NO_MORE_FILES. No SDK here, so the
// unit tests check it.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace band3::content {

class EnumeratedItems {
public:
    static constexpr uint32_t kNoMoreFiles = 0x12;  // X_ERROR_NO_MORE_FILES
    static constexpr uint32_t kENoMoreFiles = 0x80070012;  // X_E_NO_MORE_FILES
    static constexpr uint32_t kEInvalidArg = 0x80070057;   // X_E_INVALIDARG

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

    // The next item for XAM's app message 0x2000E
    // (XamAppEnumerateContentAggregate), which RB3 reads its cross-title lists
    // through, as v0.11's XAMApp answers it: `out` (out_size bytes) cleared,
    // one item copied in and `length` 1, 0 (X_E_SUCCESS); kENoMoreFiles and
    // `length` 0 when none are left; kEInvalidArg, nothing written, when an
    // item doesn't fit.
    uint32_t TakeAggregate(uint8_t* out, uint32_t out_size, uint32_t* length);

private:
    size_t item_size_;
    size_t per_enumerate_;
    size_t count_ = 0;
    size_t next_ = 0;
    std::vector<uint8_t> bytes_;
};

// The enumerators band3 serves, by handle. v0.11 gives a closed handle out
// again, often with the new object's guest block where the old one's was, so
// an entry goes when the game closes the handle (Close); the block is checked
// too, for a close band3 didn't see. Any thread.
class ServedEnumerators {
public:
    void Add(uint32_t handle, uint32_t guest_block, std::shared_ptr<EnumeratedItems> items);
    // the items for `handle`, if band3 serves it and its object's block is still
    // `guest_block`; an entry whose block changed is forgotten
    std::shared_ptr<EnumeratedItems> Find(uint32_t handle, uint32_t guest_block);
    void Close(uint32_t handle);
    // for Take on a served list, which callers share
    std::mutex& mutex() { return mutex_; }

private:
    struct Entry {
        uint32_t guest_block;
        std::shared_ptr<EnumeratedItems> items;
    };
    std::mutex mutex_;
    std::unordered_map<uint32_t, Entry> entries_;
};

}  // namespace band3::content
