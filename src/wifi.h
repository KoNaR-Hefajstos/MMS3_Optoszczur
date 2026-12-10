#pragma once
#include <stdbool.h>

/* Start connecting (non-blocking). Reconnects by itself after a drop. */
int wifi_start(void);
/* True once associated and an IPv4 address came from DHCP */
bool wifi_is_up(void);
