// wasm3 (MIT, https://github.com/wasm3/wasm3, commit 28ecb9af), the WebAssembly interpreter that runs the .rfm1
// firmwares. The SDK's build compiles src/*.cpp only, so its C sources are compiled here, as C++ (they build
// cleanly that way). See ../third_party/wasm3/LICENSE.
// m3_core.c defines the error strings, but in one translation unit wasm3.h is read before it: define them first.
#define M3_IMPLEMENT_ERROR_STRINGS
#include "../third_party/wasm3/m3_bind.c"
#include "../third_party/wasm3/m3_code.c"
#include "../third_party/wasm3/m3_compile.c"
#include "../third_party/wasm3/m3_core.c"
#include "../third_party/wasm3/m3_deterministic.c"
#include "../third_party/wasm3/m3_env.c"
#include "../third_party/wasm3/m3_exec.c"
#include "../third_party/wasm3/m3_function.c"
#include "../third_party/wasm3/m3_info.c"
#include "../third_party/wasm3/m3_module.c"
#include "../third_party/wasm3/m3_parse.c"
#include "../third_party/wasm3/m3_snapshot.c"
#include "../third_party/wasm3/m3_validate.c"
#include "../third_party/wasm3/m3_xxh64.c"
