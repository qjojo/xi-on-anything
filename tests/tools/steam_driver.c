/* Runs the Steam supervisor without the game or SDL. */
#include "../../host/steam.h"
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

int main(int argc, char **argv)
{
	if (argc > 1 && !strcmp(argv[1], "--steam-helper"))
		return xi_steam_helper(argc, argv);
#ifdef _WIN32
	if (argc == 2 && !strcmp(argv[1], "game")) {
		xi_steam_init();
		Sleep(3000);
		xi_steam_shutdown();
		return 0;
	}
#endif
	return xi_steam_probe(argc == 2 ? argv[1] : "1");
}
