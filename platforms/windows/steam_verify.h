#pragma once
#include <windows.h>

struct steam_file {
	HANDLE file;
	HANDLE directories[64];
	unsigned int directory_count;
	int rank;
	wchar_t path[32768];
};

int steam_verify_open(const wchar_t *path, struct steam_file *file);
void steam_verify_close(struct steam_file *file);
int steam_cache_find(struct steam_file *file);
int steam_cache_store(struct steam_file *file);
