#pragma once
#include <stdint.h>

// Minimal UPnP port mapping for the co-op host, so a friend on the internet can join without hand-made router
// settings. Runs in a background thread; only started when the player asks for online hosting.
void CoopUpnpStart(int port);	// find the router, open UDP `port`, read the public address
void CoopUpnpStop(void);	// close the mapping again, on a thread (the SOAP round trip blocked the frame for seconds at link loss)
void CoopUpnpStopSync(void);	// ... and waiting for it (before a new mapping; at exit the wait is 1.5 s at most)
const char *CoopUpnpStatus(void);	// short text for the HUD, empty when idle
// the router's public address (host order) while it maps the port, from GetExternalIPAddress; false before that or when it named none
bool CoopUpnpExternal(uint32_t *ip);
