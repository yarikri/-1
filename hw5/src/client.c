// client.c - берег формирует машины, наблюдатель получает все события
#include "net.h"
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static volatile sig_atomic_t interrupted;
static void on_signal(int sig) { (void)sig; interrupted = 1; }

static void reply(int fd, const char *s) {
    send(fd, s, strlen(s), 0);
}

#ifndef WATCH
// При повторе запроса параметры той же машины должны совпадать.
static void car_send(int fd, const char *msg) {
    unsigned id, seed;
    int lo, hi, limit, pct;
    if (sscanf(msg, "NEXT %u %u %d %d %d %d", &id, &seed, &lo, &hi, &limit, &pct) != 6 ||
        lo <= 0 || hi < lo || limit < 1 || (long)hi * limit > 2147483647) return;
    int r = rand_r(&seed) % 100;
    int size = r < 60 ? 1 : r < 80 ? 2 : r < 90 ? 3 : 4;
    if (size > limit) size = limit;
    int mass = size * (lo + rand_r(&seed) % (hi - lo + 1));
    int emergency = rand_r(&seed) % 100 < pct;
    char ans[96];
    snprintf(ans, sizeof ans, "CAR %u %d %d %d", id, size, mass, emergency);
    reply(fd, ans);
}
#endif

int main(int argc, char **argv) {
#ifdef WATCH
    if (argc != 3) { dprintf(2, "Запуск: %s IP порт\n", argv[0]); return 2; }
    const char *hello = "HELLO observer";
#else
    if (argc != 4 || (strcmp(argv[3], "left") && strcmp(argv[3], "right"))) {
        dprintf(2, "Запуск: %s IP порт left|right\n", argv[0]); return 2;
    }
    const char *hello = !strcmp(argv[3], "left") ? "HELLO left" : "HELLO right";
#endif
    int fd = udp_open(argv[1], argv[2], false);
    if (fd < 0) return 2;
    struct sigaction sa = { .sa_handler = on_signal };
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    struct pollfd p = {fd, POLLIN, 0};
    long last = now_ms(), next = 0;
    int rc = 0;
    bool joined = false;
    while (!interrupted) {
        long now = now_ms();
        if (now - last >= 6000) {
            dprintf(2, "Сервер не отвечает\n");
            rc = 3;
            break;
        }
        if (now >= next) {
            reply(fd, hello);
            next = now + 400;
        }
        if (poll(&p, 1, 100) <= 0) continue;
        char buf[PACKET];
        ssize_t n = recv(fd, buf, sizeof buf - 1, 0);
        if (n <= 0) continue;
        buf[n] = 0;
        last = now_ms();
        if (!strncmp(buf, "STOP ", 5)) {
            reply(fd, "ACK");
            dprintf(1, "%s", buf + 5);
            break;
        }
        if (!strcmp(buf, "OK")) {
            if (!joined) dprintf(1, "Подключение принято\n");
            joined = true;
        } else if (!strncmp(buf, "DATA ", 5)) dprintf(1, "%s", buf + 5);
#ifndef WATCH
        else if (!strncmp(buf, "NEXT ", 5)) car_send(fd, buf);
#endif
    }
    if (interrupted) reply(fd, "BYE");
    close(fd);
    return rc;
}
