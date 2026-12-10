#ifndef CACHE_H
#define CACHE_H

#include <stddef.h>
#include <stdbool.h>
#include <pthread.h>
#include "http.h"

#define INITIAL_CACHE_CAPACITY 16384
#define MAX_CACHE_ENTRIES 256
#define CHUNK_SIZE 4096

typedef struct {
    char url[MAX_URL_LEN], host[256], port[16], path[MAX_URL_LEN];
    char *data;
    size_t size;
    size_t capacity;
    bool is_complete; //завершение загрузки
    bool has_error; 
    int ref_count; //сколько потоков работают с этой ячейкой 
    pthread_mutex_t mutex;
    pthread_cond_t cond;
} CacheEntry;

CacheEntry *cache_get_or_create(const char *url, const char *host, const char *port, const char *path);
void cache_release(CacheEntry *entry);

#endif