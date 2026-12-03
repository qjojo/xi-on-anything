/* Isolate discovery from the real registry and installed Steam games. */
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
	if (key == HKEY_CURRENT_USER && getenv("XI_STEAM_TEST_HKLM"))
		return ERROR_FILE_NOT_FOUND;
	if (key == HKEY_LOCAL_MACHINE &&
	    (!(flags & RRF_SUBKEY_WOW6432KEY) || wcscmp(value, L"InstallPath")))
		return ERROR_FILE_NOT_FOUND;
	DWORD count = GetEnvironmentVariableW(L"XI_STEAM_TEST_ROOT", data,
					      *bytes / sizeof(wchar_t));
	if (!count)
		return ERROR_FILE_NOT_FOUND;
	if (count >= *bytes / sizeof(wchar_t))
		return ERROR_MORE_DATA;
	*bytes = (count + 1) * sizeof(wchar_t);
	return ERROR_SUCCESS;
}

#define RegGetValueW test_registry
#include "../../platforms/windows/steam_find.c"
