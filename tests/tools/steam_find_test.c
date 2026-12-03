/* Isolate discovery from the real Steam registry. */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <stdlib.h>
#include <string.h>

static LSTATUS WINAPI test_registry(HKEY key, LPCWSTR subkey, LPCWSTR value,
				    DWORD flags, LPDWORD type, PVOID data,
				    LPDWORD bytes)
{
	(void)type;
	if (wcscmp(subkey, L"Software\\Valve\\Steam"))
		return ERROR_FILE_NOT_FOUND;
	const wchar_t *env = L"XI_STEAM_TEST_ROOT";
	if (key == HKEY_CURRENT_USER) {
		if (wcscmp(value, L"SteamPath"))
			return ERROR_FILE_NOT_FOUND;
	} else if (key == HKEY_LOCAL_MACHINE) {
		if (wcscmp(value, L"InstallPath"))
			return ERROR_FILE_NOT_FOUND;
		env = flags & RRF_SUBKEY_WOW6432KEY ? L"XI_STEAM_TEST_HKLM32" :
						      L"XI_STEAM_TEST_HKLM64";
	} else {
		return ERROR_FILE_NOT_FOUND;
	}
	DWORD count =
		GetEnvironmentVariableW(env, data, *bytes / sizeof(wchar_t));
	if (!count)
		return ERROR_FILE_NOT_FOUND;
	if (count >= *bytes / sizeof(wchar_t))
		return ERROR_MORE_DATA;
	*bytes = (count + 1) * sizeof(wchar_t);
	return ERROR_SUCCESS;
}

#define RegGetValueW test_registry
#include "../../platforms/windows/steam_find.c"
