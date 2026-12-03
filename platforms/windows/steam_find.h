#ifndef XI_STEAM_FIND_H
#define XI_STEAM_FIND_H

#include <windows.h>

HMODULE steam_find_api(HMODULE (*load)(const wchar_t *path));

#endif
