/* Runs the Steam lifecycle without the game or SDL. */
#include "../../host/steam.h"

int main(int argc, char **argv)
{
	if (argc == 2)
		return xi_steam_probe(argv[1]);
	if (!xi_steam_init())
		return 1;
	xi_steam_frame();
	xi_steam_shutdown();
	xi_steam_shutdown();
	return 0;
}
