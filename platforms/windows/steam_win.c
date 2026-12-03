/*
 * Optional Steamworks connection for FFXI NA on desktop Windows.
 * Uses the public flat C ABI from the player's DLL. No SDK files ship here.
 * https://partner.steamgames.com/doc/sdk/api
 * https://partner.steamgames.com/doc/api/ISteamApps#BIsSubscribedApp
 */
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

static HMODULE api;
static int active;
static struct steam_file selected;
static void(__cdecl *run_callbacks)(void);
static void(__cdecl *shutdown_api)(void);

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

static void disconnect_api(void)
{
	if (active) {
		active = 0;
		shutdown_api();
		fprintf(stderr, "steam: disconnected\n");
	}
	if (api)
		FreeLibrary(api);
	api = NULL;
	steam_verify_close(&selected);
	run_callbacks = NULL;
	shutdown_api = NULL;
}

static int consider_api(const wchar_t *path)
{
	struct steam_file candidate;
	if (!steam_verify_open(path, &candidate))
		return 0;
	if (!selected.file || candidate.rank < selected.rank) {
		steam_verify_close(&selected);
		selected = candidate;
	} else {
		steam_verify_close(&candidate);
	}
	return selected.rank == 0;
}

static int connect_api(void)
{
	if (active)
		return 1;
	char configured_id[32], configured_path[32768];
	const char *id = steam_setting("FFXI_STEAM_APP_ID", L"AppId",
				       configured_id, sizeof configured_id);
	if (!id || !*id || !strcmp(id, "0"))
		return 0;
	if (strcmp(id, "230330")) {
		fprintf(stderr,
			"steam: this prototype supports FFXI NA App ID 230330 only\n");
		return 0;
	}
	const char *path = steam_setting("FFXI_STEAM_API", L"ApiLibrary",
					 configured_path,
					 sizeof configured_path);
	if (path && *path) {
		wchar_t wide[32768];
		if (!((strlen(path) > 2 && path[1] == ':' &&
		       (path[2] == '\\' || path[2] == '/')) ||
		      (path[0] == '\\' && path[1] == '\\')) ||
		    !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path,
					 -1, wide,
					 sizeof wide / sizeof *wide)) {
			fprintf(stderr,
				"steam: FFXI_STEAM_API must be an absolute UTF-8 path\n");
			return 0;
		}
		consider_api(wide);
	} else {
		if (!steam_cache_find(&selected))
			steam_find_api(consider_api);
	}
	if (!selected.file || !steam_cache_store(&selected)) {
		fprintf(stderr,
			"steam: no approved API DLL available; tracking disabled\n");
		disconnect_api();
		return 0;
	}
	/* No candidate code runs until its full file hash has been accepted. */
	api = LoadLibraryExW(selected.path, NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
	if (!api) {
		fprintf(stderr, "steam: verified API DLL could not load\n");
		disconnect_api();
		return 0;
	}
	char utf8[32768];
	if (WideCharToMultiByte(CP_UTF8, 0, selected.path, -1, utf8,
				sizeof utf8, NULL, NULL))
		fprintf(stderr, "steam: verified API library: %s\n", utf8);
	int(__cdecl * init_flat)(char *) = (int(__cdecl *)(
		char *))GetProcAddress(api, "SteamAPI_InitFlat");
	bool(__cdecl * init_legacy)(void) =
		(bool(__cdecl *)(void))GetProcAddress(api, "SteamAPI_Init");
	void *(__cdecl * apps_fn)(void) = (void *(
		__cdecl *)(void))GetProcAddress(api, "SteamAPI_SteamApps_v008");
	void *(__cdecl * utils_fn)(void) =
		(void *(__cdecl *)(void))GetProcAddress(
			api, "SteamAPI_SteamUtils_v011");
	if (!utils_fn)
		utils_fn = (void *(__cdecl *)(void))GetProcAddress(
			api, "SteamAPI_SteamUtils_v010");
	bool(__cdecl * subscribed)(void *, uint32_t) =
		(bool(__cdecl *)(void *, uint32_t))GetProcAddress(
			api, "SteamAPI_ISteamApps_BIsSubscribedApp");
	uint32_t(__cdecl * get_app_id)(void *) = (uint32_t(__cdecl *)(
		void *))GetProcAddress(api, "SteamAPI_ISteamUtils_GetAppID");
	run_callbacks = (void(__cdecl *)(void))GetProcAddress(
		api, "SteamAPI_RunCallbacks");
	shutdown_api =
		(void(__cdecl *)(void))GetProcAddress(api, "SteamAPI_Shutdown");
	if ((!init_flat && !init_legacy) || !apps_fn || !utils_fn ||
	    !subscribed || !get_app_id || !run_callbacks || !shutdown_api) {
		fprintf(stderr,
			"steam: API DLL lacks required public flat exports\n");
		disconnect_api();
		return 0;
	}
	/*
	 * RestartAppIfNecessary would launch the installed PlayOnline viewer.
	 * Set the App ID only for this process instead.
	 */
	if (!SetEnvironmentVariableA("SteamAppId", id) ||
	    !SetEnvironmentVariableA("SteamGameId", id)) {
		fprintf(stderr,
			"steam: cannot set process App ID (Windows error %lu)\n",
			GetLastError());
		disconnect_api();
		return 0;
	}
	char error[1024] = { 0 }; /* SteamErrMsg */
	int ok = init_flat ? init_flat(error) == 0 : init_legacy();
	if (!ok) {
		fprintf(stderr,
			"steam: initialization failed%s%s; Steam must run as the same user and own FFXI\n",
			error[0] ? ": " : "", error);
		disconnect_api();
		return 0;
	}
	active = 1;
	void *apps = apps_fn();
	void *utils = utils_fn();
	uint32_t actual = utils ? get_app_id(utils) : 0;
	if (actual != 230330 || !apps || !subscribed(apps, 230330)) {
		fprintf(stderr,
			"steam: rejected session (App ID %u; FFXI ownership required)\n",
			actual);
		disconnect_api();
		return 0;
	}
	fprintf(stderr,
		"steam: connected; App ID %u, FFXI ownership verified, PID %lu\n",
		actual, GetCurrentProcessId());
	fflush(stderr);
	return 1;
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
	if (!SetEnvironmentVariableA("SteamAppId", "230330") ||
	    !SetEnvironmentVariableA("SteamGameId", "230330") ||
	    !connect_api()) {
		InterlockedExchange(&shared->status, -1);
		UnmapViewOfFile(shared);
		return 1;
	}
	InterlockedIncrement(&shared->heartbeat);
	InterlockedExchange(&shared->status, 1);
	while (WaitForMultipleObjects(2, handles, FALSE, 250) == WAIT_TIMEOUT) {
		run_callbacks();
		InterlockedIncrement(&shared->heartbeat);
	}
	disconnect_api();
	UnmapViewOfFile(shared);
	return 0;
}
#endif
