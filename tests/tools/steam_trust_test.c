/* Test-only replacement for Authenticode, linked only into fixture runners. */
#define WIN32_LEAN_AND_MEAN
#include "../../platforms/windows/steam_trust.h"
#include <bcrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fixture_hashes.h"

int steam_trust_file(HANDLE file, const wchar_t *path)
{
	BCRYPT_ALG_HANDLE algorithm = NULL;
	BCRYPT_HASH_HANDLE hash = NULL;
	unsigned char data[32768], digest[32];
	DWORD count;
	int ok = 0;
	LARGE_INTEGER zero = { 0 };
	(void)path;
	if (getenv("XI_STEAM_TEST_TRUST_HANG"))
		Sleep(INFINITE);
	if (!SetFilePointerEx(file, zero, NULL, FILE_BEGIN) ||
	    BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM,
					NULL, 0) < 0 ||
	    BCryptCreateHash(algorithm, &hash, NULL, 0, NULL, 0, 0) < 0)
		goto done;
	for (;;) {
		if (!ReadFile(file, data, sizeof data, &count, NULL))
			goto done;
		if (!count)
			break;
		if (BCryptHashData(hash, data, count, 0) < 0)
			goto done;
	}
	if (BCryptFinishHash(hash, digest, sizeof digest, 0) < 0)
		goto done;
	char hex[65];
	for (unsigned int i = 0; i < sizeof digest; i++)
		snprintf(hex + i * 2, 3, "%02x", digest[i]);
	for (unsigned int i = 0;
	     i < sizeof fixture_hashes / sizeof *fixture_hashes; i++)
		if (!strcmp(hex, fixture_hashes[i]))
			ok = 1;
done:
	if (hash)
		BCryptDestroyHash(hash);
	if (algorithm)
		BCryptCloseAlgorithmProvider(algorithm, 0);
	return ok;
}
