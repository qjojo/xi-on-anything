/* Lock file identity and its resolved path before checking executable trust. */
#if defined(_WIN32) && !defined(FFXI_UWP)
#define WIN32_LEAN_AND_MEAN
#include "steam_verify.h"
#include "steam_trust.h"
#include <stdio.h>
#include <string.h>
#include <wchar.h>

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

static int amd64_dll(HANDLE file)
{
	IMAGE_DOS_HEADER dos;
	IMAGE_NT_HEADERS64 pe;
	DWORD count;
	LARGE_INTEGER offset = { 0 };

	if (!SetFilePointerEx(file, offset, NULL, FILE_BEGIN) ||
	    !ReadFile(file, &dos, sizeof dos, &count, NULL) ||
	    count != sizeof dos || dos.e_magic != IMAGE_DOS_SIGNATURE ||
	    dos.e_lfanew < (LONG)sizeof dos || dos.e_lfanew > 1024 * 1024)
		return 0;
	offset.QuadPart = dos.e_lfanew;
	if (!SetFilePointerEx(file, offset, NULL, FILE_BEGIN) ||
	    !ReadFile(file, &pe, sizeof pe, &count, NULL) || count != sizeof pe)
		return 0;
	offset.QuadPart = 0;
	return SetFilePointerEx(file, offset, NULL, FILE_BEGIN) &&
	       pe.Signature == IMAGE_NT_SIGNATURE &&
	       pe.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 &&
	       (pe.FileHeader.Characteristics & IMAGE_FILE_DLL) &&
	       pe.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC;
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
	    before.nFileSizeHigh || before.nFileSizeLow > 128 * 1024 * 1024)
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
	if (!amd64_dll(file->file) || !steam_trust_file(file->file, file->path))
		goto fail;
	return 1;
fail:
	steam_verify_close(file);
	return 0;
}

#endif
