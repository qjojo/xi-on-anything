#pragma once
#include <windows.h>

/* Calls verify for each registered local Steam installation until accepted. */
int steam_find_client(int (*verify)(const wchar_t *path));
