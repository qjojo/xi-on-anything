#pragma once
#include <windows.h>

#define STEAM_SHARED_MAGIC 0x5853544d

struct steam_shared {
	DWORD magic;
	LONG status;
	LONG heartbeat;
};

const char *steam_setting(const char *env, const wchar_t *key, char *value,
			  int capacity);
