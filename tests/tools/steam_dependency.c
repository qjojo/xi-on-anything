/* Non-system import fixtures exercise dependency verification and loading. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
	(void)instance;
	(void)reserved;
	const char *path = getenv("XI_STEAM_TEST_DEP_MARKER");
	if (reason == DLL_PROCESS_ATTACH && path) {
		FILE *file = fopen(path, "a");
		if (file) {
			fputs("loaded\n", file);
			fclose(file);
		}
	}
	return TRUE;
}

#ifdef XI_STEAM_TEST_VSTDLIB
__declspec(dllimport) int tier0_fixture(void);
__declspec(dllexport) int vstdlib_fixture(void)
{
	return tier0_fixture();
}
#else
__declspec(dllexport) int tier0_fixture(void)
{
	return 1;
}
#endif
