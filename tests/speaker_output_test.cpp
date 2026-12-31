// Checks what the settings say of the speakers the game's sound plays on
// (src/Audio/speaker_output.h).

#include <doctest/doctest.h>
#include <string>
#include "src/Audio/speaker_output.h"

using namespace band3::audio;

namespace {
bool Has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }
}  // namespace

TEST_CASE("Speakers on Windows: 5.1 or stereo, as the device's speaker setup") {
    const SpeakerOutput surround{.surround = true, .windows = true};
    CHECK(SpeakerValue(surround) == "5.1 surround");
    CHECK(Has(SpeakerAbout(surround), "playing in 5.1"));

    const SpeakerOutput stereo{.windows = true};
    CHECK(SpeakerValue(stereo) == "Stereo");
    CHECK(Has(SpeakerAbout(stereo), "Windows' sound settings"));
    CHECK(Has(SpeakerAbout(stereo), "restart band3"));
}

TEST_CASE("Speakers on Linux: six channels don't mean that 5.1 is playing") {
    // PulseAudio and PipeWire take six channels for stereo speakers too
    const SpeakerOutput surround{.surround = true};
    CHECK(SpeakerValue(surround) == "Set by your system");
    CHECK_FALSE(Has(SpeakerAbout(surround), "playing in 5.1"));
    CHECK(Has(SpeakerAbout(surround), "mixes it down"));
    CHECK_FALSE(Has(SpeakerAbout(surround), "Windows"));

    const SpeakerOutput stereo;
    CHECK(SpeakerValue(stereo) == "Stereo");
    CHECK_FALSE(Has(SpeakerAbout(stereo), "Windows"));
    CHECK(Has(SpeakerAbout(stereo), "restart band3"));
}

TEST_CASE("Speakers: band3's own reasons for stereo come before the device's") {
    CHECK(Has(SpeakerAbout({.pipewire = true}), "pipewire_audio"));
    CHECK(Has(SpeakerAbout({.pipewire = true, .forced_stereo = true}), "apu.force_stereo"));
}
