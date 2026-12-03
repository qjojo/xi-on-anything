#ifndef XI_STEAM_FIND_H
#define XI_STEAM_FIND_H

#include <windows.h>

int steam_find_api(int (*load)(const wchar_t *path));

#endif
