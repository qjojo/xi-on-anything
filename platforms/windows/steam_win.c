/* Optional FFXI tracking through a verified installed Steam client. */
#include "../../host/steam.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#if defined(_WIN32) && !defined(FFXI_UWP)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "steam_find.h"
#include "steam_verify.h"
#include "steam_process.h"
#include "steam_client.h"

static struct steam_file files[3];
static const wchar_t *const names[] = { L"tier0_s64.dll", L"vstdlib_s64.dll",
					L"steamclient64.dll" };

/* Launcher starts can use settings beside the executable. */
const char *steam_setting(const char *env, const wchar_t *key, char *value,
			  int capacity)
{
	const char *override = getenv(env);
	if (override)
		return override;
	wchar_t file[32768], setting[32768];
	DWORD count =
		GetModuleFileNameW(NULL, file, sizeof file / sizeof *file);
	if (!count || count >= sizeof file / sizeof *file)
		return NULL;
	wchar_t *name = wcsrchr(file, L'\\');
	if (!name || (size_t)(name - file) + 14 >= sizeof file / sizeof *file)
		return NULL;
	wcscpy(name + 1, L"xi-steam.ini");
	if (!GetPrivateProfileStringW(L"Steam", key, L"", setting,
				      sizeof setting / sizeof *setting, file))
		return NULL;
	if (!WideCharToMultiByte(CP_UTF8, 0, setting, -1, value, capacity, NULL,
				 NULL))
		return NULL;
	return value;
}

static void close_files(void)
{
	for (unsigned int i = 0; i < 3; i++)
		steam_verify_close(&files[i]);
}

static int verify_client(const wchar_t *root)
{
	wchar_t path[32768], resolved[32768];

	if (wcslen(root) > 32000)
		return 0;
	swprintf(path, 32768, L"%ls\\steamclient64.dll", root);
	if (!steam_verify_open(path, &files[2]))
		return 0;
	wcscpy(resolved, files[2].path);
	wchar_t *name = wcsrchr(resolved, L'\\');
	if (!name)
		goto fail;
	*name = 0;
	for (unsigned int i = 0; i < 2; i++) {
		swprintf(path, 32768, L"%ls\\%ls", resolved, names[i]);
		if (!steam_verify_open(path, &files[i]))
			goto fail;
		/* Dependencies must resolve to the same locked directory. */
		if (_wcsicmp(files[i].path, path))
			goto fail;
	}
	return 1;
fail:
	close_files();
	return 0;
}

static int connect_api(void)
{
	if (!steam_find_client(verify_client)) {
		fprintf(stderr,
			"steam: no verified client installation; tracking disabled\n");
		return 0;
	}
	for (unsigned int i = 0; i < 3; i++) {
		if (GetModuleHandleW(names[i])) {
			fprintf(stderr,
				"steam: client module already loaded; tracking disabled\n");
			close_files();
			return 0;
		}
	}
	HMODULE client = NULL;
	for (unsigned int i = 0; i < 3; i++) {
		/* Preload verified dependencies without a PATH search. */
		client = LoadLibraryExW(files[i].path, NULL,
					LOAD_LIBRARY_SEARCH_SYSTEM32);
		if (!client) {
			fprintf(stderr,
				"steam: verified client could not load (error %lu)\n",
				GetLastError());
			return 0;
		}
	}
	fprintf(stderr, "steam: verified installed client and dependencies\n");
	/* Keep modules and locks until helper exit, including on failure. */
	return steam_client_start(client);
}

int xi_steam_helper(int argc, char **argv)
{
	HANDLE handles[3];
	if (argc != 5)
		return 2;
	for (int i = 0; i < 3; i++) {
		char *end;
		unsigned long long value = strtoull(argv[i + 2], &end, 16);
		if (!*argv[i + 2] || *end || !value)
			return 2;
		handles[i] = (HANDLE)(uintptr_t)value;
	}
	struct steam_shared *shared =
		MapViewOfFile(handles[2], FILE_MAP_READ | FILE_MAP_WRITE, 0, 0,
			      sizeof *shared);
	if (!shared || shared->magic != STEAM_SHARED_MAGIC)
		return 2;
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX |
		     SEM_NOOPENFILEERRORBOX);
	if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32) ||
	    !SetEnvironmentVariableA("SteamAppId", "230330") ||
	    !SetEnvironmentVariableA("SteamGameId", "230330") ||
	    !connect_api()) {
		InterlockedExchange(&shared->status, -1);
		steam_client_stop();
		UnmapViewOfFile(shared);
		return 1;
	}
	InterlockedIncrement(&shared->heartbeat);
	InterlockedExchange(&shared->status, 1);
	while (WaitForMultipleObjects(2, handles, FALSE, 250) == WAIT_TIMEOUT) {
		if (!steam_client_step()) {
			InterlockedExchange(&shared->status, -1);
			break;
		}
		InterlockedIncrement(&shared->heartbeat);
	}
	steam_client_stop();
	fprintf(stderr, "steam: disconnected\n");
	UnmapViewOfFile(shared);
	return 0;
}
#endif
