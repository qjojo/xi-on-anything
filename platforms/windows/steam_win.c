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

static HMODULE api;
static int active;
static ULONGLONG next_callbacks;
static void(__cdecl *run_callbacks)(void);
static void(__cdecl *shutdown_api)(void);

/* Launcher starts can use settings beside the executable. */
static const char *steam_setting(const char *env, const wchar_t *key,
				 char *value, int capacity)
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

void xi_steam_shutdown(void)
{
	if (active) {
		active = 0;
		shutdown_api();
		fprintf(stderr, "steam: disconnected\n");
	}
	if (api)
		FreeLibrary(api);
	api = NULL;
	run_callbacks = NULL;
	shutdown_api = NULL;
}

static HMODULE load_api(const wchar_t *path)
{
	HMODULE module =
		LoadLibraryExW(path, NULL,
			       LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
				       LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
	if (!module)
		return NULL;
	const char *required[] = {
		"SteamAPI_SteamApps_v008",
		"SteamAPI_ISteamApps_BIsSubscribedApp",
		"SteamAPI_ISteamUtils_GetAppID",
		"SteamAPI_RunCallbacks",
		"SteamAPI_Shutdown",
	};
	int valid = (GetProcAddress(module, "SteamAPI_InitFlat") ||
		     GetProcAddress(module, "SteamAPI_Init")) &&
		    (GetProcAddress(module, "SteamAPI_SteamUtils_v011") ||
		     GetProcAddress(module, "SteamAPI_SteamUtils_v010"));
	for (size_t i = 0; i < sizeof required / sizeof *required; i++)
		valid = valid && GetProcAddress(module, required[i]) != NULL;
	if (!valid) {
		FreeLibrary(module);
		return NULL;
	}
	char utf8[32768];
	if (WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8, sizeof utf8, NULL,
				NULL))
		fprintf(stderr, "steam: API library: %s\n", utf8);
	return module;
}

int xi_steam_init(void)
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
		api = load_api(wide);
	} else {
		api = steam_find_api(load_api);
	}
	if (!api) {
		fprintf(stderr,
			"steam: no compatible API DLL found; set FFXI_STEAM_API to a trusted steam_api64.dll\n");
		return 0;
	}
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
		xi_steam_shutdown();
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
		xi_steam_shutdown();
		return 0;
	}
	char error[1024] = { 0 }; /* SteamErrMsg */
	int ok = init_flat ? init_flat(error) == 0 : init_legacy();
	if (!ok) {
		fprintf(stderr,
			"steam: initialization failed%s%s; Steam must run as the same user and own FFXI\n",
			error[0] ? ": " : "", error);
		xi_steam_shutdown();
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
		xi_steam_shutdown();
		return 0;
	}
	if (atexit(xi_steam_shutdown)) {
		fprintf(stderr, "steam: cannot register shutdown\n");
		xi_steam_shutdown();
		return 0;
	}
	next_callbacks = 0;
	fprintf(stderr,
		"steam: connected; App ID %u, FFXI ownership verified, PID %lu\n",
		actual, GetCurrentProcessId());
	fflush(stderr);
	return 1;
}

void xi_steam_frame(void)
{
	if (active && GetTickCount64() >= next_callbacks) {
		next_callbacks = GetTickCount64() + 250;
		run_callbacks();
	}
}

int xi_steam_probe(const char *seconds)
{
	char *end;
	long duration = strtol(seconds, &end, 10);
	if (!*seconds || *end || duration < 1 || duration > 300) {
		fprintf(stderr, "--steam-probe: seconds from 1 to 300\n");
		return 2;
	}
	if (!xi_steam_init())
		return 1;
	fprintf(stderr,
		"steam: API-only probe for %ld seconds; no game sign-in\n",
		duration);
	fflush(stderr);
	ULONGLONG until = GetTickCount64() + (ULONGLONG)duration * 1000;
	while (GetTickCount64() < until) {
		xi_steam_frame();
		Sleep(100);
	}
	xi_steam_shutdown();
	return 0;
}
#endif
