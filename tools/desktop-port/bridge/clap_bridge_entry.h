// SPDX-License-Identifier: MIT
#pragma once

bool echo_entry_init(const char* pluginPath);
void echo_entry_deinit(void);
const void* echo_entry_get_factory(const char* factoryId);
