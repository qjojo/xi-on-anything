#pragma once
#include <windows.h>

/* Requires Authenticode trust and an approved signing certificate. */
int steam_trust_file(HANDLE file, const wchar_t *path);
