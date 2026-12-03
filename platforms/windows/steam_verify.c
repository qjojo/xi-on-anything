/* Pin DLL bytes before execution, and hold file and path locks until unload. */
#if defined(_WIN32) && !defined(FFXI_UWP)
#define WIN32_LEAN_AND_MEAN
#include "steam_verify.h"
#include <bcrypt.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

/* Tests supply fixture hashes at compile time; there is no runtime bypass. */
#ifndef XI_STEAM_HASHES_HEADER
#define XI_STEAM_HASHES_HEADER "steam_hashes.h"
#endif
#include XI_STEAM_HASHES_HEADER

void steam_verify_close(struct steam_file *file)
{
	if (file->file && file->file != INVALID_HANDLE_VALUE)
		CloseHandle(file->file);
	for (unsigned int i = 0; i < file->directory_count; i++)
		CloseHandle(file->directories[i]);
	memset(file, 0, sizeof *file);
}

static HANDLE open_file(const wchar_t *path)
{
	return CreateFileW(
		path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
		FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
}

static int hash_rank(HANDLE file)
{
	BCRYPT_ALG_HANDLE algorithm = NULL;
	BCRYPT_HASH_HANDLE hash = NULL;
	unsigned char data[32768], digest[32];
	DWORD count;
	int rank = -1;
	if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM,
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
	for (unsigned int i = 0; i < sizeof steam_hashes / sizeof *steam_hashes;
	     i++) {
		if (!strcmp(hex, steam_hashes[i])) {
			rank = (int)i;
			break;
		}
	}
done:
	if (hash)
		BCryptDestroyHash(hash);
	if (algorithm)
		BCryptCloseAlgorithmProvider(algorithm, 0);
	return rank;
}

static int lock_directories(struct steam_file *file)
{
	/* Use the resolved local path, not a junction or network alias. */
	if (wcsncmp(file->path, L"\\\\?\\", 4) || file->path[5] != L':' ||
	    file->path[6] != L'\\')
		return 0;
	for (wchar_t *p = file->path + 7; *p; p++) {
		if (*p != L'\\')
			continue;
		if (file->directory_count >= 64)
			return 0;
		*p = 0;
		HANDLE dir = CreateFileW(file->path, FILE_READ_ATTRIBUTES,
					 FILE_SHARE_READ | FILE_SHARE_WRITE,
					 NULL, OPEN_EXISTING,
					 FILE_FLAG_BACKUP_SEMANTICS |
						 FILE_FLAG_OPEN_REPARSE_POINT,
					 NULL);
		*p = L'\\';
		if (dir == INVALID_HANDLE_VALUE)
			return 0;
		file->directories[file->directory_count++] = dir;
		BY_HANDLE_FILE_INFORMATION info;
		if (!GetFileInformationByHandle(dir, &info) ||
		    !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
		    (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
			return 0;
	}
	return 1;
}

int steam_verify_open(const wchar_t *path, struct steam_file *file)
{
	memset(file, 0, sizeof *file);
	file->file = open_file(path);
	if (file->file == INVALID_HANDLE_VALUE)
		goto fail;
	BY_HANDLE_FILE_INFORMATION before, after;
	if (!GetFileInformationByHandle(file->file, &before) ||
	    (before.dwFileAttributes &
	     (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
	    before.nFileSizeHigh || before.nFileSizeLow > 16 * 1024 * 1024)
		goto fail;
	DWORD count = GetFinalPathNameByHandleW(file->file, file->path, 32768,
						FILE_NAME_NORMALIZED);
	if (!count || count >= 32768 || !lock_directories(file))
		goto fail;
	/* A parent may have moved before its lock was acquired. */
	HANDLE again = open_file(file->path);
	int same = again != INVALID_HANDLE_VALUE &&
		   GetFileInformationByHandle(again, &after) &&
		   before.dwVolumeSerialNumber == after.dwVolumeSerialNumber &&
		   before.nFileIndexHigh == after.nFileIndexHigh &&
		   before.nFileIndexLow == after.nFileIndexLow;
	if (again != INVALID_HANDLE_VALUE)
		CloseHandle(again);
	if (!same)
		goto fail;
	file->rank = hash_rank(file->file);
	if (file->rank < 0)
		goto fail;
	return 1;
fail:
	steam_verify_close(file);
	return 0;
}

static int cache_path(wchar_t *path, int rank)
{
	DWORD count = GetEnvironmentVariableW(L"LOCALAPPDATA", path, 32000);
	if (!count || count >= 32000 || count < 3 || path[1] != L':' ||
	    (path[2] != L'\\' && path[2] != L'/'))
		return 0;
	wcscat(path, L"\\xi-on-anything");
	CreateDirectoryW(path, NULL);
	wcscat(path, L"\\steam");
	CreateDirectoryW(path, NULL);
	wcscat(path, L"\\");
	count = (DWORD)wcslen(path);
	for (unsigned int i = 0; i < 64; i++)
		path[count + i] = (wchar_t)steam_hashes[rank][i];
	path[count + 64] = 0;
	CreateDirectoryW(path, NULL);
	wcscat(path, L"\\steam_api64.dll");
	return 1;
}

int steam_cache_find(struct steam_file *file)
{
	wchar_t path[32768];
	for (unsigned int i = 0; i < sizeof steam_hashes / sizeof *steam_hashes;
	     i++) {
		if (cache_path(path, (int)i) && steam_verify_open(path, file)) {
			if (file->rank == (int)i)
				return 1;
			steam_verify_close(file);
		}
	}
	return 0;
}

int steam_cache_store(struct steam_file *file)
{
	wchar_t path[32768];
	if (!cache_path(path, file->rank))
		return 0;
	HANDLE out = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW,
				 FILE_ATTRIBUTE_NORMAL, NULL);
	if (out != INVALID_HANDLE_VALUE) {
		LARGE_INTEGER zero = { 0 };
		int ok = SetFilePointerEx(file->file, zero, NULL, FILE_BEGIN);
		unsigned char data[32768];
		DWORD count = 0, written;
		while (ok) {
			ok = ReadFile(file->file, data, sizeof data, &count,
				      NULL);
			if (!ok || !count)
				break;
			ok = WriteFile(out, data, count, &written, NULL) &&
			     written == count;
		}
		CloseHandle(out);
		if (!ok) {
			DeleteFileW(path);
			return 0;
		}
	}
	struct steam_file cached;
	if (!steam_verify_open(path, &cached))
		return 0;
	if (cached.rank != file->rank) {
		steam_verify_close(&cached);
		return 0;
	}
	steam_verify_close(file);
	*file = cached;
	return 1;
}
#endif
