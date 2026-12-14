// udp.c - адрес сервера и время для повторной отправки
#include "net.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

long now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

int udp_open(const char *ip, const char *port, bool server) {
    struct sockaddr_in addr = { .sin_family = AF_INET };
    char *end;
    long n = strtol(port, &end, 10);
    if (*end || n < 1 || n > 65535 || inet_pton(AF_INET, ip, &addr.sin_addr) != 1) {
        dprintf(2, "Укажите IPv4 и порт от 1 до 65535\n");
        return -1;
    }
    addr.sin_port = htons(n);
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { perror("socket"); return -1; }
    // connect у UDP задает адрес для send и фильтрует входящие пакеты.
    int rc = server ? bind(fd, (struct sockaddr *)&addr, sizeof addr)
                    : connect(fd, (struct sockaddr *)&addr, sizeof addr);
    if (rc < 0) { perror("UDP"); close(fd); return -1; }
    return fd;
}
