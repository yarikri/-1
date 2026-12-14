// net.h - обмен датаграммами между сервером, берегами и наблюдателями
#pragma once
#include "common.h"
#include <stdbool.h>

enum { OBSERVER = 2, PACKET = 1400 };
long now_ms(void);
int udp_open(const char *ip, const char *port, bool server);

int net_start(World *w, const char *ip, const char *port);
void net_poll(int ms);
bool net_connected(int bank);
bool net_arrival(int bank);
void net_event(World *w, int role, const char *line);
void net_close(void);
