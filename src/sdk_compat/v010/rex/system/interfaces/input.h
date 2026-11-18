// Port stub (rexglue 0.11 port, removed by Milestone B): rexglue v0.10's input
// system interface, which band3's InputSystem implemented.
// See src/sdk_compat/v010/README.md.
#pragma once

#include <rex/input/input.h>

namespace rex::system {

class IInputSystem {
 public:
  virtual ~IInputSystem() = default;
  virtual X_STATUS Setup() = 0;
  virtual void Shutdown() = 0;
};

}  // namespace rex::system
