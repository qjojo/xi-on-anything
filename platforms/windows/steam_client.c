/*
 * Minimal Windows x64 ABI, checked against Valve's Proton SDK 1.50 headers.
 * Uses SteamClient020, SteamApps008 and SteamUtils010; no SDK files ship here.
 */
#if defined(_WIN32) && !defined(FFXI_UWP)
#define WIN32_LEAN_AND_MEAN
#include "steam_client.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

struct client_vtable {
	int (*create_pipe)(void *);
	bool (*release_pipe)(void *, int);
	int (*connect_user)(void *, int);
	void *unused3;
	void (*release_user)(void *, int, int);
	void *unused5[4];
	void *(*get_utils)(void *, int, const char *);
	void *unused10[5];
	void *(*get_apps)(void *, int, int, const char *);
	void *unused16[7];
	bool (*shutdown)(void *);
};

struct apps_vtable {
	void *unused0[6];
	bool (*subscribed)(void *, uint32_t);
};

struct utils_vtable {
	void *unused0[9];
	uint32_t (*app_id)(void *);
};

struct callback {
	int user;
	int id;
	void *data;
	int size;
};

_Static_assert(sizeof(void *) == 8, "Steam client requires Windows x64");
_Static_assert(sizeof(struct callback) == 24, "Steam callback ABI");

static void *client;
static struct client_vtable *methods;
static int pipe, user;
static bool (*get_callback)(int, struct callback *, int *);
static bool (*free_callback)(int);
static void (*release_memory)(int);

void steam_client_stop(void)
{
	if (!client)
		return;
	if (user)
		methods->release_user(client, pipe, user);
	if (pipe)
		methods->release_pipe(client, pipe);
	release_memory(1);
	methods->shutdown(client);
	client = NULL;
	pipe = user = 0;
}

int steam_client_start(HMODULE module)
{
	void *(*factory)(const char *, int *) =
		(void *)GetProcAddress(module, "CreateInterface");

	get_callback = (void *)GetProcAddress(module, "Steam_BGetCallback");
	free_callback =
		(void *)GetProcAddress(module, "Steam_FreeLastCallback");
	release_memory = (void *)GetProcAddress(
		module, "Steam_ReleaseThreadLocalMemory");
	if (!factory || !get_callback || !free_callback || !release_memory) {
		fprintf(stderr, "steam: required client exports unavailable\n");
		return 0;
	}
	client = factory("SteamClient020", NULL);
	if (!client) {
		fprintf(stderr, "steam: SteamClient020 unavailable\n");
		return 0;
	}
	methods = *(struct client_vtable **)client;
	pipe = methods->create_pipe(client);
	if (!pipe || !(user = methods->connect_user(client, pipe))) {
		fprintf(stderr,
			"steam: could not connect to the signed-in Steam user\n");
		return 0;
	}
	void *utils = methods->get_utils(client, pipe, "SteamUtils010");
	void *apps = methods->get_apps(client, user, pipe,
				       "STEAMAPPS_INTERFACE_VERSION008");
	if (!utils || !apps) {
		fprintf(stderr,
			"steam: required client interfaces unavailable\n");
		return 0;
	}
	struct utils_vtable *utils_api = *(struct utils_vtable **)utils;
	struct apps_vtable *apps_api = *(struct apps_vtable **)apps;
	uint32_t actual = utils_api->app_id(utils);
	if (actual != 230330 || !apps_api->subscribed(apps, 230330)) {
		fprintf(stderr,
			"steam: rejected session (App ID %u; FFXI ownership required)\n",
			actual);
		return 0;
	}
	fprintf(stderr,
		"steam: connected; App ID %u, FFXI ownership verified, PID %lu\n",
		actual, GetCurrentProcessId());
	return 1;
}

int steam_client_step(void)
{
	struct callback message;
	int ignored = 0;

	for (unsigned int i = 0; i < 256; i++) {
		if (!get_callback(pipe, &message, &ignored))
			break;
		/* SteamServersDisconnected_t and SteamShutdown_t. */
		int disconnected = message.id == 103 || message.id == 704;
		free_callback(pipe);
		if (disconnected) {
			fprintf(stderr,
				"steam: client disconnected; tracking disabled\n");
			return 0;
		}
	}
	release_memory(0);
	return 1;
}
#endif
