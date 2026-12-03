/* Versioned client ABI fixture. It never connects to Steam. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

__declspec(dllimport) int tier0_fixture(void);
__declspec(dllimport) int vstdlib_fixture(void);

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

static int create_pipe(void *self)
{
	(void)self;
	record("pipe");
	return getenv("XI_STEAM_TEST_NO_PIPE") ? 0 : 1;
}

static int connect_user(void *self, int pipe)
{
	char id[32];
	(void)self;
	(void)pipe;
	record("init");
	fail_at("init");
	if (!GetEnvironmentVariableA("SteamAppId", id, sizeof id) ||
	    strcmp(id, "230330") || !tier0_fixture() || !vstdlib_fixture())
		return 0;
	return getenv("XI_STEAM_TEST_FAIL") ? 0 : 1;
}

static bool release_pipe(void *self, int pipe)
{
	(void)self;
	(void)pipe;
	record("release_pipe");
	return true;
}

static void release_user(void *self, int pipe, int user)
{
	(void)self;
	(void)pipe;
	(void)user;
	record("release_user");
}

static bool shutdown_client(void *self)
{
	(void)self;
	fail_at("shutdown");
	record("shutdown");
	return true;
}

static bool subscribed(void *self, uint32_t id)
{
	(void)self;
	return id == 230330 && !getenv("XI_STEAM_TEST_UNOWNED");
}

static uint32_t app_id(void *self)
{
	(void)self;
	return getenv("XI_STEAM_TEST_WRONG_APP") ? 480 : 230330;
}

static void *apps_table[7] = { [6] = subscribed };
static void *utils_table[10] = { [9] = app_id };
static void *apps_object = apps_table, *utils_object = utils_table;

static void *get_utils(void *self, int pipe, const char *version)
{
	(void)self;
	(void)pipe;
	return strcmp(version, "SteamUtils010") ||
			       getenv("XI_STEAM_TEST_NO_UTILS") ?
		       NULL :
		       &utils_object;
}

static void *get_apps(void *self, int user, int pipe, const char *version)
{
	(void)self;
	(void)user;
	(void)pipe;
	return strcmp(version, "STEAMAPPS_INTERFACE_VERSION008") ||
			       getenv("XI_STEAM_TEST_NO_APPS") ?
		       NULL :
		       &apps_object;
}

static void *client_table[24] = {
	[0] = create_pipe,	[1] = release_pipe, [2] = connect_user,
	[4] = release_user,	[9] = get_utils,    [15] = get_apps,
	[23] = shutdown_client,
};
static void *client_object = client_table;

__declspec(dllexport) void *CreateInterface(const char *version, int *result)
{
	(void)result;
	return strcmp(version, "SteamClient020") ||
			       getenv("XI_STEAM_TEST_NO_CLIENT") ?
		       NULL :
		       &client_object;
}

struct callback {
	int user, id;
	void *data;
	int size;
};

#ifdef XI_STEAM_TEST_MISSING_EXPORT
#define Steam_BGetCallback MissingCallback
#endif
__declspec(dllexport) bool
Steam_BGetCallback(int pipe, struct callback *message, int *ignored)
{
	static int pending;
	(void)pipe;
	(void)ignored;
	fail_at("callbacks");
	if (pending && !getenv("XI_STEAM_TEST_FLOOD")) {
		pending = 0;
		return false;
	}
	pending = 1;
	record("callbacks");
	memset(message, 0, sizeof *message);
	message->id = getenv("XI_STEAM_TEST_DISCONNECT") ? 103 : 304;
	return true;
}

__declspec(dllexport) bool Steam_FreeLastCallback(int pipe)
{
	(void)pipe;
	record("free_callback");
	return true;
}

__declspec(dllexport) void Steam_ReleaseThreadLocalMemory(int exit_thread)
{
	(void)exit_thread;
}
