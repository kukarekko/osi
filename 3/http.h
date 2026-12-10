#ifndef HTTP_H
#define HTTP_H

#include <stddef.h>

#define MAX_URL_LEN 2048
#define MAX_HEADER_LEN 8192

int send_all(int sock, const char *buf, size_t len);
int parse_http_request(const char *req, char *url_out, char *host_out, char *port_out, char *path_out);
int connect_to_origin(const char *host, const char *port);

#endif