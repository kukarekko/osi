#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>

#include "http.h"

int send_all(int sock, const char *buf, size_t len) { //отправляет все байты гарантированно
    size_t total = 0;
    while (total < len) {
        ssize_t n = send(sock, buf + total, len - total, 0);
        if (n <= 0) {
            return -1;
        }
        total += n;
    }
    return 0;
}

int parse_http_request(const char *req, char *url_out, char *host_out, char *port_out, char *path_out) {
    char method[16], url[MAX_URL_LEN], version[16], host_port[256];
    if (sscanf(req, "%15s %2047s %15s", method, url, version) != 3) {
        return -1;
    }
    
    if (strcmp(method, "GET") != 0) { //проверяем что метод гэт
        return -1;
    }
    strcpy(url_out, url); //копируем
    
    if (strncmp(url, "http://", 7) != 0) { //смотрим что первые 7 символов то что нужно
        return -1;
    }
    const char *host_start = url + 7; //без http://

    const char *slash = strchr(host_start, '/'); //первое вхждение
    if (slash == NULL) {  //если нет слэшей
        if (strlen(host_start) == 0 || strlen(host_start) >= sizeof(host_port)) {
            return -1;
        }

        strcpy(host_port, host_start);
        strcpy(path_out, "/"); //корневая стр любого сайта с слэшом по стандарту
    } else {
        size_t len = slash - host_start; //хост
        if (len == 0 ||len >= sizeof(host_port)) {
            return -1;
        }
        memcpy(host_port, host_start, len);
        host_port[len] = '\0';
        strcpy(path_out, slash);
    }

    char *colon = strchr(host_port, ':');
    if (colon == NULL) {
        strcpy(host_out, host_port);
        strcpy(port_out, "80");
    } else {
        *colon ='\0'; //разделяем на хост и порт
        if (strlen(host_port) == 0 || strlen(colon + 1) == 0 || strlen(colon + 1) >= 16) {
            return -1;
        }
        strcpy(host_out, host_port);
        strcpy(port_out, colon + 1);
    }
    return 0;
}

int connect_to_origin(const char *host, const char *port) { //подключ к хосту
    struct addrinfo hints, *res, *rp;
    int sock = -1;
    memset(&hints, 0, sizeof(hints)); //обнуляем 
    hints.ai_family = AF_UNSPEC;     //IPv4 IPv6
    hints.ai_socktype = SOCK_STREAM; //TCP-сокет

    if (getaddrinfo(host, port, &hints, &res) != 0) {
        return -1;
    }

    for (rp = res; rp != NULL; rp = rp->ai_next) { //по всем найденым адресам
        sock = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (sock < 0) {
            continue;
        }

        if (connect(sock, rp->ai_addr, rp->ai_addrlen) == 0) {
            break; //установили соеденение
        }
        close(sock);
        sock = -1;
    }
    freeaddrinfo(res);
    return sock;
}