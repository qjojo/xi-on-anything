/* Find a Steam API DLL beside the host or in Steam's installed libraries. */
#if defined(_WIN32) && !defined(FFXI_UWP)
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0a00
#endif
#define WIN32_LEAN_AND_MEAN
#include "steam_find.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define STEAM_PATH_CAP 4096

struct steam_search {
	HMODULE (*load)(const wchar_t *);
	ULONGLONG deadline;
	unsigned int remaining;
};

static int absolute_path(const wchar_t *path)
{
	return (wcslen(path) > 2 && path[1] == L':' &&
		(path[2] == L'\\' || path[2] == L'/')) ||
	       (path[0] == L'\\' && path[1] == L'\\');
}

static int append_path(wchar_t *out, const wchar_t *dir, const wchar_t *name)
{
	if (wcslen(dir) + wcslen(name) + 2 > STEAM_PATH_CAP)
		return 0;
	wcscpy(out, dir);
	wcscat(out, L"\\");
	wcscat(out, name);
	return 1;
}

static HMODULE find_in_dir(const wchar_t *dir, unsigned int depth,
			   struct steam_search *search)
{
	wchar_t path[STEAM_PATH_CAP];
	DWORD attrs = GetFileAttributesW(dir);
	if (!search->remaining || GetTickCount64() >= search->deadline ||
	    attrs == INVALID_FILE_ATTRIBUTES ||
	    !(attrs & FILE_ATTRIBUTE_DIRECTORY) ||
	    (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
		return NULL;
	--search->remaining;
	if (!append_path(path, dir, L"steam_api64.dll"))
		return NULL;
	attrs = GetFileAttributesW(path);
	if (attrs != INVALID_FILE_ATTRIBUTES &&
	    !(attrs &
	      (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
		HMODULE module = search->load(path);
		if (module)
			return module;
	}
	if (!depth || !append_path(path, dir, L"*"))
		return NULL;
	WIN32_FIND_DATAW entry;
	HANDLE handle = FindFirstFileW(path, &entry);
	if (handle == INVALID_HANDLE_VALUE)
		return NULL;
	HMODULE module = NULL;
	do {
		if (!search->remaining || GetTickCount64() >= search->deadline)
			break;
		--search->remaining;
		if (!(entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
		    (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
		    !wcscmp(entry.cFileName, L".") ||
		    !wcscmp(entry.cFileName, L".."))
			continue;
		if (append_path(path, dir, entry.cFileName))
			module = find_in_dir(path, depth - 1, search);
	} while (!module && FindNextFileW(handle, &entry));
	FindClose(handle);
	return module;
}

static HMODULE find_in_library(const wchar_t *root, struct steam_search *search)
{
	wchar_t common[STEAM_PATH_CAP];
	search->remaining = 100000;
	if (!absolute_path(root) ||
	    !append_path(common, root, L"steamapps\\common"))
		return NULL;
	return find_in_dir(common, 8, search);
}

/* Steam's KeyValues file uses quoted paths with escaped backslashes. */
static int next_token(char **cursor, char *out, size_t capacity)
{
	char *p = *cursor;
	for (;;) {
		while (isspace((unsigned char)*p))
			p++;
		if (p[0] != '/' || p[1] != '/')
			break;
		while (*p && *p != '\n')
			p++;
	}
	if (!*p)
		return 0;
	if (*p == '{' || *p == '}') {
		*cursor = p + 1;
		return *p;
	}
	int quoted = *p == '"';
	if (quoted)
		p++;
	size_t size = 0;
	while (*p && (quoted ? *p != '"' :
			       !isspace((unsigned char)*p) && *p != '{' &&
				       *p != '}')) {
		if (quoted && *p == '\\' && (p[1] == '\\' || p[1] == '"'))
			p++;
		if (size + 1 >= capacity)
			return 0;
		out[size++] = *p++;
	}
	if (quoted && *p++ != '"')
		return 0;
	out[size] = 0;
	*cursor = p;
	return 's';
}

static HMODULE find_other_libraries(const wchar_t *root,
				    struct steam_search *search)
{
	wchar_t path[STEAM_PATH_CAP];
	if (!append_path(path, root, L"steamapps\\libraryfolders.vdf"))
		return NULL;
	FILE *file = _wfopen(path, L"rb");
	if (!file)
		return NULL;
	/* Bound both parsing and directory walks on malformed library files. */
	char *data = malloc(1024 * 1024 + 1);
	if (!data) {
		fclose(file);
		return NULL;
	}
	size_t size = fread(data, 1, 1024 * 1024, file);
	int complete = !ferror(file) && fgetc(file) == EOF;
	fclose(file);
	data[size] = 0;
	char *cursor = data;
	if (size >= 3 && !memcmp(cursor, "\xef\xbb\xbf", 3))
		cursor += 3;
	char key[STEAM_PATH_CAP], value[STEAM_PATH_CAP];
	int depth = 0, token;
	unsigned int libraries = 0;
	HMODULE module = NULL;
	while (complete && !module && libraries < 32 &&
	       GetTickCount64() < search->deadline &&
	       (token = next_token(&cursor, key, sizeof key))) {
		if (token == '{') {
			depth++;
			continue;
		}
		if (token == '}') {
			if (--depth < 0)
				break;
			continue;
		}
		token = next_token(&cursor, value, sizeof value);
		if (token == '{') {
			depth++;
			continue;
		}
		if (token != 's')
			break;
		int modern = depth == 2 && !strcmp(key, "path");
		int legacy = depth == 1 && *key &&
			     strspn(key, "0123456789") == strlen(key);
		if ((!modern && !legacy) ||
		    !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value,
					 -1, path, STEAM_PATH_CAP) ||
		    !_wcsicmp(path, root))
			continue;
		libraries++;
		module = find_in_library(path, search);
	}
	free(data);
	return module;
}

HMODULE steam_find_api(HMODULE (*load)(const wchar_t *))
{
	struct steam_search search = {
		.load = load,
		.deadline = GetTickCount64() + 5000,
		.remaining = 1,
	};
	wchar_t root[STEAM_PATH_CAP];
	DWORD count = GetModuleFileNameW(NULL, root, STEAM_PATH_CAP);
	if (count && count < STEAM_PATH_CAP) {
		wchar_t *name = wcsrchr(root, L'\\');
		if (name) {
			*name = 0;
			HMODULE module = find_in_dir(root, 0, &search);
			if (module)
				return module;
		}
	}
	DWORD bytes = sizeof root;
	LSTATUS status = RegGetValueW(HKEY_CURRENT_USER,
				      L"Software\\Valve\\Steam", L"SteamPath",
				      RRF_RT_REG_SZ, NULL, root, &bytes);
	if (status != ERROR_SUCCESS) {
		bytes = sizeof root;
		status = RegGetValueW(HKEY_LOCAL_MACHINE,
				      L"Software\\Valve\\Steam", L"InstallPath",
				      RRF_RT_REG_SZ | RRF_SUBKEY_WOW6432KEY,
				      NULL, root, &bytes);
	}
	if (status != ERROR_SUCCESS || !absolute_path(root))
		return NULL;
	HMODULE module = find_in_library(root, &search);
	return module ? module : find_other_libraries(root, &search);
}
#endif
