// The opt-in firmware screen (Linux, so the standalone MPCs only). The code in src/screen/ is FM1EXXL's
// (https://github.com/Echoscape/FM1EXXL, GPL-3.0), which builds on XYZ's and VADER's overlay code (MIT, credited in
// screens_ovl.c). Taken as is, with casts so it compiles as C++ (build.py compiles only .cpp files) and the stb_image
// path changed. It runs only when Content/screen-on.txt exists: see FM1Remote.cpp startScreen() and the README.
#if defined(__linux__)
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wmissing-designated-field-initializers"
#endif
#undef _GNU_SOURCE
#include "screen/frame_hook.c"
#undef _GNU_SOURCE
#include "screen/screens_ovl.c"
#endif
