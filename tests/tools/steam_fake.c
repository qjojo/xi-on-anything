/* Public Steam C ABI fixture. It never connects to Steam. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static void record(const char *event)
{
	FILE *file = fopen(getenv("XI_STEAM_TEST_LOG"), "a");

	if (file) {
		fprintf(file, "%s\n", event);
		fclose(file);
	}
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
	(void)instance;
	(void)reserved;
	if (reason == DLL_PROCESS_ATTACH &&
	    getenv("XI_STEAM_TEST_LOAD_MARKER")) {
		FILE *file = fopen(getenv("XI_STEAM_TEST_LOAD_MARKER"), "w");
		if (file) {
			fprintf(file, "%lu", GetCurrentProcessId());
			fclose(file);
		}
	}
	return TRUE;
}

static void fail_at(const char *point)
{
	const char *mode = getenv("XI_STEAM_TEST_CRASH");
	if (mode && !strcmp(mode, point))
		TerminateProcess(GetCurrentProcess(), 91);
	mode = getenv("XI_STEAM_TEST_HANG");
	if (mode && !strcmp(mode, point))
		Sleep(INFINITE);
}

static int initialize(void)
{
	char id[32];

	record("init");
	fail_at("init");
	if (!GetEnvironmentVariableA("SteamAppId", id, sizeof(id)) ||
	    strcmp(id, "230330"))
		return 1;
	return getenv("XI_STEAM_TEST_FAIL") != NULL;
}

#ifdef XI_STEAM_TEST_LEGACY
__declspec(dllexport) bool SteamAPI_Init(void)
{
	return !initialize();
}
#else
__declspec(dllexport) int SteamAPI_InitFlat(char *error)
{
	int result = initialize();

	if (result)
		strcpy(error, "fixture rejected initialization");
	return result;
}
#endif

#ifndef XI_STEAM_TEST_MISSING
__declspec(dllexport) void SteamAPI_RunCallbacks(void)
{
	fail_at("callbacks");
	record("callbacks");
}

__declspec(dllexport) void SteamAPI_Shutdown(void)
{
	fail_at("shutdown");
	record("shutdown");
}

__declspec(dllexport) void *SteamAPI_SteamApps_v008(void)
{
	return (void *)1;
}

#ifdef XI_STEAM_TEST_LEGACY
__declspec(dllexport) void *SteamAPI_SteamUtils_v010(void)
#else
__declspec(dllexport) void *SteamAPI_SteamUtils_v011(void)
#endif
{
	return (void *)1;
}

__declspec(dllexport) bool SteamAPI_ISteamApps_BIsSubscribedApp(void *self,
								uint32_t id)
{
	(void)self;
	return id == 230330 && !getenv("XI_STEAM_TEST_UNOWNED");
}

__declspec(dllexport) uint32_t SteamAPI_ISteamUtils_GetAppID(void *self)
{
	(void)self;
	return getenv("XI_STEAM_TEST_WRONG_APP") ? 480 : 230330;
}
#endif
