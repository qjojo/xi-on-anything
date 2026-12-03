#pragma once
#include <windows.h>

/* Versioned direct client ABI. These calls belong only in the helper. */
int steam_client_start(HMODULE module);
int steam_client_step(void);
void steam_client_stop(void);
