#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <signal.h>
#include <string.h>
#include <stdlib.h>
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>
#include <stdbool.h>
#include "http.h"
#include "cache.h"

#define PORT 66

static void *client_thread(void *arg) {
    int client_socket = *(int*)arg; //дескриптор сокета клиента
    free(arg);
    char req_buf[MAX_HEADER_LEN];
    size_t total = 0;

    while (total < sizeof(req_buf) - 1) { //читаем http-заголовок пока не встретим пустую строку \r\n\r\n
        ssize_t n = recv(client_socket, req_buf + total, sizeof(req_buf) - 1 - total, 0);
        if (n <= 0) {
            close(client_socket);
            return NULL;
        }

        total += n;
        req_buf[total] = '\0';
        if (strstr(req_buf, "\r\n\r\n") != NULL) {
            break;
        }
    }

    char url[MAX_HEADER_LEN], host[256], port[16], path[MAX_URL_LEN];

    if (parse_http_request(req_buf, url, host, port, path) < 0) { //плохой запрос
        const char *bad_req = "HTTP/1.0 400 Bad Request\r\nConnection: close\r\n\r\n";
        send_all(client_socket, bad_req, strlen(bad_req));
        close(client_socket);
        return NULL;
    }

    CacheEntry *entry = cache_get_or_create(url, host, port, path);
    if (!entry) { //записи нет 
        const char *srv_err = "HTTP/1.0 503 Service Unavailable\r\nConnection: close\r\n\r\n";
        send_all(client_socket, srv_err, strlen(srv_err));
        close(client_socket);
        return NULL;
    }

    size_t sent_offset = 0; //сколько уже отправил
    char chunk[CHUNK_SIZE];

    while (1) {
        pthread_mutex_lock(&entry->mutex);

        while (sent_offset == entry->size && !entry->is_complete) {
            pthread_cond_wait(&entry->cond, &entry->mutex);
        }

        if (entry->has_error && sent_offset == entry->size) {
            pthread_mutex_unlock(&entry->mutex);
            break;
        }

        if (entry->is_complete && sent_offset == entry->size) {
            pthread_mutex_unlock(&entry->mutex);
            break;
        }

        size_t to_send = entry->size - sent_offset;
        if (to_send > sizeof(chunk)) {
            to_send = sizeof(chunk);
        }

        memcpy(chunk, entry->data + sent_offset, to_send);
        sent_offset += to_send;

        pthread_mutex_unlock(&entry->mutex);

        if (send_all(client_socket, chunk, to_send) < 0) {
            break;
        }
    }
    cache_release(entry);
    close(client_socket);
    return NULL;
}

int main(void) {
    signal(SIGPIPE, SIG_IGN); 
    int server_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (server_socket < 0) {
        perror("socket");
        return 1;
    }

    int opt = 1;
    setsockopt(server_socket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)); // при перезапуске прокси не будет ждать освобождение порта

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr)); //обнуляет
    addr.sin_family = AF_INET; 
    addr.sin_addr.s_addr = htonl(INADDR_ANY); //указывает на какие ip принимать подключ
    addr.sin_port = htons(PORT); //на какой порт

    if (bind(server_socket, (struct sockaddr*)&addr, sizeof(addr)) < 0) { //все вход тсп пакеты на этот айпи ипорт направлять на этот адрес
        perror("bind");
        close(server_socket);
        return 1;
    }

    if (listen(server_socket, SOMAXCONN) < 0) {
        perror("listen");
        close(server_socket);
        return 1;
    }

    while (1) {
        int* client_socket = malloc(sizeof(int));
        if (!client_socket) {
            continue;
        }
        *client_socket = accept(server_socket, NULL, NULL);
        if (*client_socket < 0) {
            free(client_socket);
            continue;
        }

        pthread_t tid;
        if (pthread_create(&tid, NULL, client_thread, client_socket) != 0) {
            close(*client_socket);
            free(client_socket);
        } else {
            pthread_detach(tid);
        }
    }

    return 0;
}