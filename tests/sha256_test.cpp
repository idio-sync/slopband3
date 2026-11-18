// Checks SHA-256 (src/Net/sha256.cpp), which checks a downloaded update's zip
// against GitHub's digest, with FIPS 180-2's test vectors.

#include <doctest/doctest.h>
#include <ostream>
#include <string>
#include "src/Net/sha256.h"

using namespace band3::net;

TEST_CASE("SHA-256 matches the standard's test vectors") {
    CHECK(Sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(Sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(Sha256Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK(Sha256Hex(std::string(1000000, 'a')) ==
          "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST_CASE("SHA-256 over pieces is the same as over the whole") {
    const std::string text(1000000, 'a');
    // pieces that straddle blocks unevenly, and empty ones
    for (const size_t piece : {size_t{1}, size_t{7}, size_t{63}, size_t{64}, size_t{65}, size_t{4096}}) {
        Sha256 hash;
        for (size_t at = 0; at < text.size(); at += piece) {
            hash.Update(std::string_view(text).substr(at, piece));
            hash.Update(std::string_view());
        }
        CHECK(Hex(hash.Finish()) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    }
    // the padding's edge: 55 bytes fit in one block with the length, 56 don't
    CHECK(Sha256Hex(std::string(55, 'a')) == "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318");
    CHECK(Sha256Hex(std::string(56, 'a')) == "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a");
}
