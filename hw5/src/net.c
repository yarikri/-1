// net.c - сервер UDP. Адрес клиента запоминаем по его первой датаграмме.
#include "world.h"
#include "net.h"
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CLIENTS 64
typedef struct {
    struct sockaddr_in addr;
    long seen;                   // время последнего HELLO, 0 - свободно
    int role;
} Peer;

static Peer peers[CLIENTS];
static World *w;
static int fd;
static bool closing;
static char summary[PACKET - 64];

// Номер запроса принадлежит берегу и сохраняется при перезапуске клиента.
static struct {
    unsigned id, seed;
    long retry;
    bool waiting, ready;
} requests[2];

int net_start(World *model, const char *ip, const char *port) {
    w = model;
    fd = udp_open(ip, port, true);
    return fd;
}

static void tell(Peer *p, const char *s) {
    sendto(fd, s, strlen(s), MSG_DONTWAIT, (struct sockaddr *)&p->addr, sizeof p->addr);
}

static Peer *shore(int b) {
    for (int i = 0; i < CLIENTS; i++)
        if (peers[i].seen && peers[i].role == b) return &peers[i];
    return NULL;
}
bool net_connected(int b) { return shore(b) != NULL; }

static void snapshot(Peer *p) {
    const Ferry *f = &w->ferry;
    if (!f->on) { tell(p, "DATA Ждём начала работы переправы\n"); return; }
    static const char *const state[] = {"погрузка", "закрытие аппарели", "в пути", "выгрузка"};
    char buf[640], st[200];
    ferry_status(w, st, sizeof st);
    snprintf(buf, sizeof buf, "DATA [t=%04d] Состояние: %s, %s: %s, очереди: %d и %d, "
             "рейсов: %d, перевезено: %d. Паром %s\n", w->now, state[f->state],
             f->state == F_CROSSING ? "берег отправления" : "берег", BANK[f->bank],
             w->q[0].n, w->q[1].n, f->trips, w->delivered, st);
    tell(p, buf);
}

static void join_peer(struct sockaddr_in addr, int role) {
    if (closing || (role != OBSERVER && shore(role))) return;
    for (int i = 0; i < CLIENTS; i++) if (!peers[i].seen) {
        Peer *p = &peers[i];
        *p = (Peer){addr, now_ms(), role};
        tell(p, "OK");
        if (role == OBSERVER) snapshot(p);
        else {
            requests[role].retry = 0;
            char s[160];
            snprintf(s, sizeof s, "DATA Берег: %s, в очереди: %d\n", BANK[role], w->q[role].n);
            tell(p, s);
        }
        dprintf(1, "Подключён: %s\n", role == OBSERVER ? "наблюдатель" : BANK[role]);
        return;
    }
}

static void receive(void) {
    char msg[128];
    struct sockaddr_in addr;
    socklen_t len = sizeof addr;
    ssize_t n = recvfrom(fd, msg, sizeof msg - 1, MSG_DONTWAIT, (struct sockaddr *)&addr, &len);
    if (n <= 0) return;
    msg[n] = 0;
    Peer *p = NULL;
    for (int i = 0; i < CLIENTS; i++)
        if (peers[i].seen && peers[i].addr.sin_port == addr.sin_port &&
            peers[i].addr.sin_addr.s_addr == addr.sin_addr.s_addr) { p = &peers[i]; break; }
    if (!p) {
        if (!strcmp(msg, "HELLO left")) join_peer(addr, LEFT);
        if (!strcmp(msg, "HELLO right")) join_peer(addr, RIGHT);
        if (!strcmp(msg, "HELLO observer")) join_peer(addr, OBSERVER);
        return;
    }
    if (!strcmp(msg, "BYE") || (closing && !strcmp(msg, "ACK"))) {
        p->seen = 0;
        return;
    }
    if (closing) return;
    if (!strncmp(msg, "HELLO ", 6)) {
        p->seen = now_ms();
        tell(p, "OK");
        return;
    }
    int b = p->role;
    if (b == OBSERVER || !requests[b].waiting || requests[b].ready) return;
    unsigned id;
    int size, mass, emergency;
    if (sscanf(msg, "CAR %u %d %d %d", &id, &size, &mass, &emergency) != 4 ||
        id != requests[b].id || size < 1 || size > w->cfg.size_max ||
        mass < (long)size * w->cfg.mass_min || mass > (long)size * w->cfg.mass_max ||
        (emergency != 0 && emergency != 1)) return;
    w->incoming[b] = (Car){ .size = size, .mass = mass, .emergency = emergency };
    requests[b].ready = true;
}

void net_poll(int ms) {
    struct pollfd p = {fd, POLLIN, 0};
    if (poll(&p, 1, ms) > 0 && (p.revents & POLLIN)) receive();
    long now = now_ms();
    for (int i = 0; i < CLIENTS; i++)
        if (peers[i].seen && now - peers[i].seen >= 2000) peers[i].seen = 0;
}

bool net_arrival(int b) {
    if (requests[b].ready) {
        requests[b].ready = requests[b].waiting = false;
        return true;
    }
    if (!requests[b].waiting) {
        requests[b].waiting = true;
        requests[b].id++;
        requests[b].seed = (unsigned)rand();
        requests[b].retry = 0;
    }
    Peer *p = shore(b);
    long now = now_ms();
    if (p && now >= requests[b].retry) {
        char msg[128];
        snprintf(msg, sizeof msg, "NEXT %u %u %d %d %d %d", requests[b].id, requests[b].seed,
                 w->cfg.mass_min, w->cfg.mass_max, w->cfg.size_max, w->cfg.emergency_pct);
        tell(p, msg);
        requests[b].retry = now + 150;
    }
    return false;
}

// Обычные события отправляются сразу. Итоги передаются вместе с командой остановки.
void net_event(World *model, int role, const char *line) {
    if (model->stop && role == OBSERVER) {
        size_t used = strlen(summary);
        snprintf(summary + used, sizeof summary - used, "%s", line);
        return;
    }
    char msg[PACKET];
    snprintf(msg, sizeof msg, "DATA %s", line);
    for (int i = 0; i < CLIENTS; i++) {
        Peer *p = &peers[i];
        if (p->seen && (p->role == OBSERVER || p->role == role)) tell(p, msg);
    }
}

void net_close(void) {
    closing = true;
    char end[PACKET], reason[256];
    snprintf(end, sizeof end, "STOP %sСервер завершён\n", summary);
    snprintf(reason, sizeof reason, "STOP Сервер завершён: %s\n", w->stop);
    // В UDP нет конца потока. Повторяем STOP до ACK, но не ждём ушедших бесконечно.
    long until = now_ms() + 1500, retry = 0;
    while (now_ms() < until) {
        long now = now_ms();
        int remaining = 0;
        for (int i = 0; i < CLIENTS; i++) if (peers[i].seen) {
            remaining++;
            if (now >= retry) tell(&peers[i], peers[i].role == OBSERVER ? end : reason);
        }
        if (!remaining) break;
        if (now >= retry) retry = now + 150;
        net_poll(25);
    }
    close(fd);
}
