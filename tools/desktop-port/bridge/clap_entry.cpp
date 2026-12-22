// Exports clap_entry. clap-wrapper recompiles this file for each format (CLAP, VST3).
// SPDX-License-Identifier: MIT

#include <clap/clap.h>

#include "clap_bridge_entry.h"

extern "C"
{
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
#endif
    // clap/entry.h already declares clap_entry as CLAP_EXPORT extern; repeating the attribute
    // on the definition makes MinGW's GCC reject it.
    const clap_plugin_entry_t clap_entry = {
        CLAP_VERSION_INIT, echo_entry_init, echo_entry_deinit, echo_entry_get_factory };
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif
}
