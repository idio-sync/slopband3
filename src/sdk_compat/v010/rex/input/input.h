// Port stub (rexglue 0.11 port, removed by Milestone B): rexglue v0.10's
// rex::input XInput types. v0.11 keeps the same structs in rex::xam; they're
// named here as v0.10 named them. See src/sdk_compat/v010/README.md.
#pragma once

#include <rex/kernel/types/status.h>
#include <rex/types.h>
#include <rex/xam/input.h>

namespace rex {
// v0.10 had the status types in rex
using kernel::X_RESULT;
using kernel::X_STATUS;
}  // namespace rex

namespace rex::input {
using namespace ::rex::xam;
}  // namespace rex::input

// v0.10 code named these without a namespace
using rex::kernel::X_ERROR_ACCESS_DENIED;
using rex::kernel::X_ERROR_ALREADY_EXISTS;
using rex::kernel::X_ERROR_DEVICE_NOT_CONNECTED;
using rex::kernel::X_ERROR_EMPTY;
using rex::kernel::X_ERROR_INVALID_PARAMETER;
using rex::kernel::X_ERROR_IO_PENDING;
using rex::kernel::X_ERROR_NO_SUCH_USER;
using rex::kernel::X_ERROR_PATH_NOT_FOUND;
using rex::kernel::X_ERROR_SUCCESS;
using rex::kernel::X_STATUS_ACCESS_DENIED;
using rex::kernel::X_STATUS_FILE_IS_A_DIRECTORY;
using rex::kernel::X_STATUS_NOT_IMPLEMENTED;
using rex::kernel::X_STATUS_SUCCESS;
using rex::kernel::X_STATUS_UNSUCCESSFUL;
