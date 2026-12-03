#pragma once
#include <windows.h>

struct steam_file {
	HANDLE file;
	HANDLE directories[64];
	unsigned int directory_count;
	wchar_t path[32768];
};

/* Locks the resolved path and verifies an AMD64 DLL before any execution. */
int steam_verify_open(const wchar_t *path, struct steam_file *file);
void steam_verify_close(struct steam_file *file);
