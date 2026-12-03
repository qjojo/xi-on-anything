/* Optional Steamworks connection. Disabled unless configured. */
#pragma once

int xi_steam_init(void);
/* Call from the sign-in or game thread. */
void xi_steam_frame(void);
void xi_steam_shutdown(void);
/* Bounded API-only test without game sign-in. */
int xi_steam_probe(const char *seconds);
