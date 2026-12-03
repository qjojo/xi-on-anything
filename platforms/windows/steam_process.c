/* Keep Steam DLLs out of the game process, with bounded helper lifetimes. */
#if defined(_WIN32) && !defined(FFXI_UWP)
#define WIN32_LEAN_AND_MEAN
#include "../../host/steam.h"
#include "steam_process.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static HANDLE job, process, stop, mapping, monitor;
static struct steam_shared *shared;
static LONG last_status;

static DWORD WINAPI supervise(void *unused)
{
	(void)unused;
	ULONGLONG deadline = GetTickCount64() + 15000;
	LONG heartbeat = 0;
	int stopping = 0;
	while (WaitForSingleObject(process, 100) == WAIT_TIMEOUT) {
		ULONGLONG now = GetTickCount64();
		if (!stopping &&
		    WaitForSingleObject(stop, 0) == WAIT_OBJECT_0) {
			stopping = 1;
			deadline = now + 2000;
		}
		LONG beat =
			InterlockedCompareExchange(&shared->heartbeat, 0, 0);
		if (!stopping && beat != heartbeat) {
			heartbeat = beat;
			deadline = now + 5000;
		}
		if (now >= deadline) {
			InterlockedExchange(&shared->status, -1);
			fprintf(stderr,
				"steam: helper timed out; tracking disabled\n");
			TerminateJobObject(job, 1);
			break;
		}
	}
	if (WaitForSingleObject(stop, 0) != WAIT_OBJECT_0) {
		InterlockedExchange(&shared->status, -1);
		fprintf(stderr, "steam: helper exited; tracking disabled\n");
	}
	return 0;
}

void xi_steam_shutdown(void)
{
	if (stop)
		SetEvent(stop);
	if (monitor && WaitForSingleObject(monitor, 3500) != WAIT_OBJECT_0) {
		/* The supervisor may still access this state. */
		TerminateJobObject(job, 1);
		last_status = -1;
		return;
	}
	if (job)
		CloseHandle(job);
	if (process)
		CloseHandle(process);
	if (monitor)
		CloseHandle(monitor);
	if (stop)
		CloseHandle(stop);
	if (shared) {
		last_status = InterlockedCompareExchange(&shared->status, 0, 0);
		UnmapViewOfFile(shared);
	}
	if (mapping)
		CloseHandle(mapping);
	job = process = stop = mapping = monitor = NULL;
	shared = NULL;
}

static HANDLE inherit_stderr(void)
{
	HANDLE copy = NULL;
	HANDLE current = GetCurrentProcess();
	if (DuplicateHandle(current, GetStdHandle(STD_ERROR_HANDLE), current,
			    &copy, 0, TRUE, DUPLICATE_SAME_ACCESS))
		return copy;
	SECURITY_ATTRIBUTES security = { sizeof security, NULL, TRUE };
	return CreateFileW(L"NUL", GENERIC_WRITE,
			   FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
			   OPEN_EXISTING, 0, NULL);
}

static int launch_helper(void)
{
	SECURITY_ATTRIBUTES security = { sizeof security, NULL, TRUE };
	HANDLE inherited[5] = { NULL };
	STARTUPINFOEXW startup = { 0 };
	PROCESS_INFORMATION child = { 0 };
	SIZE_T bytes = 0;
	int attributes_ready = 0, ok = 0;
	job = CreateJobObjectW(NULL, NULL);
	JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = { 0 };
	limits.BasicLimitInformation.LimitFlags =
		JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
	if (!job ||
	    !SetInformationJobObject(job, JobObjectExtendedLimitInformation,
				     &limits, sizeof limits))
		goto done;
	inherited[0] = OpenProcess(SYNCHRONIZE, TRUE, GetCurrentProcessId());
	inherited[1] = stop = CreateEventW(&security, TRUE, FALSE, NULL);
	inherited[2] = mapping = CreateFileMappingW(INVALID_HANDLE_VALUE,
						    &security, PAGE_READWRITE,
						    0, sizeof *shared, NULL);
	inherited[3] = inherit_stderr();
	inherited[4] = CreateFileW(L"NUL", GENERIC_READ,
				   FILE_SHARE_READ | FILE_SHARE_WRITE,
				   &security, OPEN_EXISTING, 0, NULL);
	for (unsigned int i = 0; i < 5; i++)
		if (!inherited[i] || inherited[i] == INVALID_HANDLE_VALUE)
			goto done;
	shared = MapViewOfFile(mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0,
			       sizeof *shared);
	if (!shared)
		goto done;
	shared->magic = STEAM_SHARED_MAGIC;
	InitializeProcThreadAttributeList(NULL, 1, 0, &bytes);
	startup.lpAttributeList = malloc(bytes);
	if (!startup.lpAttributeList ||
	    !InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0,
					       &bytes))
		goto done;
	attributes_ready = 1;
	if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0,
				       PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
				       inherited, sizeof inherited, NULL, NULL))
		goto done;
	wchar_t exe[32768], command[32768];
	DWORD count = GetModuleFileNameW(NULL, exe, 32768);
	if (!count || count >= 32000)
		goto done;
	swprintf(command, 32768, L"\"%ls\" --steam-helper %llx %llx %llx", exe,
		 (unsigned long long)(uintptr_t)inherited[0],
		 (unsigned long long)(uintptr_t)inherited[1],
		 (unsigned long long)(uintptr_t)inherited[2]);
	startup.StartupInfo.cb = sizeof startup;
	startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
	startup.StartupInfo.hStdInput = inherited[4];
	startup.StartupInfo.hStdOutput = inherited[3];
	startup.StartupInfo.hStdError = inherited[3];
	if (!CreateProcessW(exe, command, NULL, NULL, TRUE,
			    CREATE_SUSPENDED | CREATE_NO_WINDOW |
				    EXTENDED_STARTUPINFO_PRESENT,
			    NULL, NULL, &startup.StartupInfo, &child))
		goto done;
	process = child.hProcess;
	if (!AssignProcessToJobObject(job, process)) {
		TerminateProcess(process, 1);
		goto done;
	}
	monitor = CreateThread(NULL, 0, supervise, NULL, 0, NULL);
	if (!monitor || ResumeThread(child.hThread) == (DWORD)-1)
		goto done;
	ok = 1;
done:
	if (child.hThread)
		CloseHandle(child.hThread);
	if (attributes_ready)
		DeleteProcThreadAttributeList(startup.lpAttributeList);
	free(startup.lpAttributeList);
	for (unsigned int i = 0; i < 5; i++)
		if (i != 1 && i != 2 && inherited[i] &&
		    inherited[i] != INVALID_HANDLE_VALUE)
			CloseHandle(inherited[i]);
	if (!ok)
		xi_steam_shutdown();
	return ok;
}

int xi_steam_init(void)
{
	if (process)
		return 1;
	char configured[32];
	const char *id = steam_setting("FFXI_STEAM_APP_ID", L"AppId",
				       configured, sizeof configured);
	if (!id || !*id || !strcmp(id, "0"))
		return 0;
	if (strcmp(id, "230330")) {
		fprintf(stderr,
			"steam: only FFXI NA App ID 230330 is supported\n");
		return 0;
	}
	if (!launch_helper() || atexit(xi_steam_shutdown)) {
		fprintf(stderr,
			"steam: helper could not start; tracking disabled\n");
		xi_steam_shutdown();
		return 0;
	}
	return 1;
}

int xi_steam_probe(const char *seconds)
{
	char *end;
	long duration = strtol(seconds, &end, 10);
	if (!*seconds || *end || duration < 1 || duration > 300) {
		fprintf(stderr, "--steam-probe: seconds from 1 to 300\n");
		return 2;
	}
	if (!xi_steam_init())
		return 1;
	while (!InterlockedCompareExchange(&shared->status, 0, 0) &&
	       WaitForSingleObject(monitor, 50) == WAIT_TIMEOUT)
		;
	int ok = InterlockedCompareExchange(&shared->status, 0, 0) == 1;
	if (ok) {
		fprintf(stderr,
			"steam: API-only probe for %ld seconds; no game sign-in\n",
			duration);
		ULONGLONG until = GetTickCount64() + (ULONGLONG)duration * 1000;
		while (GetTickCount64() < until &&
		       WaitForSingleObject(monitor, 100) == WAIT_TIMEOUT)
			;
		ok = InterlockedCompareExchange(&shared->status, 0, 0) == 1;
	}
	xi_steam_shutdown();
	return ok && last_status == 1 ? 0 : 1;
}
#endif
