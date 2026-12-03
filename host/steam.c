/* Steam integration is optional and only implemented on desktop Windows. */
#include "steam.h"

#if !defined(_WIN32) || defined(FFXI_UWP)
#include <stdio.h>

int xi_steam_init(void)
{
	return 0;
}

void xi_steam_frame(void)
{
}

void xi_steam_shutdown(void)
{
}

int xi_steam_probe(const char *seconds)
{
	(void)seconds;
	fprintf(stderr, "steam: this prototype needs desktop Windows\n");
	return 2;
}
#endif
