// Port stub (rexglue 0.11 port, removed by Milestone B): rexglue v0.10's input
// device identity. See src/sdk_compat/v010/README.md.
#pragma once

#include <cstdint>
#include <string>

namespace rex::input {

constexpr uint32_t kMaxGuestUsers = 4;

enum class DeviceId : uint64_t { kInvalid = 0 };

struct DeviceInfo {
  DeviceId id = DeviceId::kInvalid;
  uint32_t ordinal = 0;
  std::string name;
  std::string guid;
  uint8_t subtype = 0x01;
  bool synthetic = false;
};

}  // namespace rex::input
