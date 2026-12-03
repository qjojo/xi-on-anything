/* Exercises the production trust policy without loading the input file. */
#define WIN32_LEAN_AND_MEAN
#include "../../platforms/windows/steam_trust.h"

int wmain(int argc, wchar_t **argv)
{
	if (argc != 2)
		return 2;
	HANDLE file = CreateFileW(argv[1], GENERIC_READ, FILE_SHARE_READ, NULL,
				  OPEN_EXISTING, 0, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return 2;
	int ok = steam_trust_file(file, argv[1]);
	CloseHandle(file);
	return ok ? 0 : 1;
}
