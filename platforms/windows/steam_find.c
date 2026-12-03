/* Registry values identify candidates, never establish trust. */
#if defined(_WIN32) && !defined(FFXI_UWP)
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0a00
#endif
#define WIN32_LEAN_AND_MEAN
#include "steam_find.h"
#include <wchar.h>

int steam_find_client(int (*verify)(const wchar_t *))
{
	const HKEY keys[] = { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE,
			      HKEY_LOCAL_MACHINE };
	const wchar_t *values[] = { L"SteamPath", L"InstallPath",
				    L"InstallPath" };
	const DWORD views[] = { 0, RRF_SUBKEY_WOW6432KEY,
				RRF_SUBKEY_WOW6464KEY };
	wchar_t path[32768];

	for (unsigned int i = 0; i < 3; i++) {
		DWORD bytes = sizeof path;
		if (RegGetValueW(keys[i], L"Software\\Valve\\Steam", values[i],
				 RRF_RT_REG_SZ | views[i], NULL, path,
				 &bytes) != ERROR_SUCCESS)
			continue;
		if (bytes < 4 * sizeof(wchar_t) || bytes > sizeof path ||
		    path[bytes / sizeof(wchar_t) - 1] != 0 ||
		    !((path[0] >= L'A' && path[0] <= L'Z') ||
		      (path[0] >= L'a' && path[0] <= L'z')) ||
		    path[1] != L':' || (path[2] != L'\\' && path[2] != L'/'))
			continue;
		if (verify(path))
			return 1;
	}
	return 0;
}
#endif
