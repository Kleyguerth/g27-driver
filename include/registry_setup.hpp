#pragma once

#include <string>

namespace g27 {

// Register 64-bit and 32-bit COM InprocServer32 + DirectInput OEMForceFeedback keys.
// Expects g27_ffb_x64.dll and g27_ffb_x86.dll next to g27_ctl.exe.
// Requires Administrator privileges.
bool register_ffb_driver(std::string* error_out = nullptr);

// Remove the registered COM and DirectInput OEMForceFeedback keys.
// Requires Administrator privileges.
bool unregister_ffb_driver(std::string* error_out = nullptr);

} // namespace g27
