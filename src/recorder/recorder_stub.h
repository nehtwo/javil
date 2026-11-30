#pragma once

namespace javil {

// Temporary stand-in for the recorder (javil.exe --record <mode>); replaced later.
// Tells the tray it started recording, waits for WM_JAVIL_STOP, reports a fake saved clip and exits.
int run_recorder_stub(const wchar_t* mode);

}  // namespace javil
