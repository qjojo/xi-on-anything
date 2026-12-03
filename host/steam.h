/* Optional Steamworks connection. Disabled unless configured. */
#pragma once

int xi_steam_init(void);
/* Internal child mode; called before game initialization. */
int xi_steam_helper(int argc, char **argv);
void xi_steam_shutdown(void);
/* Bounded API-only test without game sign-in. */
int xi_steam_probe(const char *seconds);
