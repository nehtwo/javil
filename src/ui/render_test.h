#pragma once

namespace javil {

// `--render-test <png> --theme <key> --scale <f>`: draws a fixed test card with the WIC target and aliased text.
// Returns 0 on success, non-zero on any failure.
int run_render_test(int argc, wchar_t** argv);

}  // namespace javil
