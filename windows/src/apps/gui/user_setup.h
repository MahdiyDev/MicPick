#pragma once

namespace micpick::gui {

// Handles "--setup ..." / "--cleanup" (installer choices for the current user).
// Returns the process exit code, or -1 if the command line is not a setup command.
int RunSetupCommand(const wchar_t* cmdLine);

}  // namespace micpick::gui
