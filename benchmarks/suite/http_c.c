#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static const char RESP[] =
    "HTTP/1.1 200 OK\r\n"
    "Content-Length: 4\r\n"
    "Connection: close\r\n\r\npong";

int fox_http_serve(int port, int max_reqs) {
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) return -1;
    int opt = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons((uint16_t)port);

    if (bind(srv, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        close(srv);
        return -1;
    }
    if (listen(srv, 1024) < 0) {
        close(srv);
        return -1;
    }

    char buf[1024];
    int served = 0;
    while (max_reqs <= 0 || served < max_reqs) {
        int cli = accept(srv, NULL, NULL);
        if (cli < 0) continue;
        ssize_t n = recv(cli, buf, sizeof(buf), 0);
        (void)n;
        ssize_t s = send(cli, RESP, sizeof(RESP) - 1, 0);
        (void)s;
        close(cli);
        served++;
    }
    close(srv);
    return served;
}

#ifndef BUILD_SHARED
int main(int argc, char** argv) {
    int port = (argc > 1) ? atoi(argv[1]) : 18901;
    int max_reqs = (argc > 2) ? atoi(argv[2]) : 2000;
    return fox_http_serve(port, max_reqs) >= 0 ? 0 : 1;
}
#endif
