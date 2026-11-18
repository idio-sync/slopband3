#pragma once
#include <memory>
#include <rex/system/interfaces/audio.h>

namespace rex::runtime {
class FunctionDispatcher;
}

// The SDK's audio system with band3's PipeWire driver (pw_audio.h) in place of
// SDL's: each game frame (256 samples of 5.1, big-endian) is folded to stereo
// as the SDL driver folds it and handed to PipeWire's realtime thread, which
// lets the game render the next one as it plays each. Used while
// band3::audio::pw::Running().

namespace band3::audio {

std::unique_ptr<rex::system::IAudioSystem> CreatePwAudioSystem(
    rex::runtime::FunctionDispatcher* function_dispatcher);

}
