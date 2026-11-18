// Port stub (rexglue 0.11 port, removed by Milestone C): rexglue v0.10's
// presenter, for the harness's emulated-picture capture. v0.11 doesn't expose
// the presenter; nothing captures in Milestone A. See src/sdk_compat/v010/README.md.
#pragma once

#include <cstdint>
#include <vector>

namespace rex::ui {

struct RawImage {
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  std::vector<uint8_t> data;
};

class Presenter {
 public:
  virtual ~Presenter() = default;
  bool CaptureGuestOutput(RawImage&) { return false; }
};

}  // namespace rex::ui
