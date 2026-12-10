#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/socket.h>

#include "cache.h"
#include "http.h"


static CacheEntry *cache_table[MAX_CACHE_ENTRIES];
static pthread_mutex_t cmutex = PTHREAD_MUTEX_INITIALIZER;

static void finish_fetch(CacheEntry *entry, bool has_error) {
    pthread_mutex_lock(&entry->mutex);
    entry->has_error = has_error; 
    entry->is_complete = true;
    pthread_cond_broadcast(&entry->cond); //будет всех спящ на этой ячейке
    pthread_mutex_unlock(&entry->mutex);
    cache_release(entry);
}

static void *fetcher_thread(void *arg) {
    CacheEntry *entry = (CacheEntry*)arg;
    int origin_sock = connect_to_origin(entry->host, entry->port); //подключаемся к целевому серверу
    if (origin_sock < 0) {
        finish_fetch(entry, true);
        return NULL;
    }

    char req_buf[MAX_HEADER_LEN];
    int req_len = snprintf(req_buf, sizeof(req_buf), "GET %s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n", entry->path, entry->host); //собирает запрос в буфер

    if (req_len < 0 || (size_t)req_len >= sizeof(req_buf) || send_all(origin_sock, req_buf, req_len) < 0) {
        close(origin_sock);
        finish_fetch(entry, true);
        return NULL;
    }

    char chunk[CHUNK_SIZE];
    bool fetch_err = false;

    while (1) {
        ssize_t n = recv(origin_sock, chunk, sizeof(chunk), 0); //читаем 
        if (n > 0) {
            pthread_mutex_lock(&entry->mutex);

            if (entry->size + n > entry->capacity) { //нет места
                size_t new_cap;
                if (entry->capacity == 0) {
                    new_cap = INITIAL_CACHE_CAPACITY;
                } else {
                    new_cap = entry->capacity * 2;
                }
                while (new_cap < entry->size + n) {
                    new_cap *=2;
                }
                char *new_data = realloc(entry->data, new_cap);
                if (!new_data) {
                    fetch_err = true;
                    pthread_mutex_unlock(&entry->mutex);
                    break;
                }
                entry->data = new_data;
                entry->capacity = new_cap;
            }
            memcpy(entry->data + entry->size, chunk, n);
            entry->size += n;
            pthread_cond_broadcast(&entry->cond);
            pthread_mutex_unlock(&entry->mutex);
        } else if (n == 0) {
            break;
        } else {
            fetch_err = true;
            break;
        }
    }
    close(origin_sock);
    finish_fetch(entry, fetch_err);
    return NULL;
}

static void cleaner(CacheEntry * entry) {
    pthread_mutex_destroy(&entry->mutex);
    pthread_cond_destroy(&entry->cond);
    free(entry->data);
    free(entry);
}

void cache_release(CacheEntry *entry) { //-1 работающий с ячейкой поток
    if (entry == NULL) {
        return;
    }
    pthread_mutex_lock(&cmutex);

    entry->ref_count--;

    bool in_table = false;
    for (int i = 0; i < MAX_CACHE_ENTRIES; i++) { 
        if (cache_table[i] == entry) { //есть запись
            in_table = true; 
            break;
        }
    }
    if (!in_table && entry->ref_count <= 0) {
        pthread_mutex_unlock(&cmutex);
        cleaner(entry);
        return;
    }
    pthread_mutex_unlock(&cmutex);

}

CacheEntry *cache_get_or_create(const char *url, const char *host, const char *port, const char *path) {
    pthread_mutex_lock(&cmutex);

    for (int i = 0; i < MAX_CACHE_ENTRIES; i++) { //поиск сущ записи
        if (cache_table[i] != NULL && strcmp(cache_table[i]->url, url) == 0) {//сравниваем по адресам
            cache_table[i]->ref_count++;
            CacheEntry *found = cache_table[i];
            pthread_mutex_unlock(&cmutex);
            return found;
        }
    }

    int cur_ind = -1;
    for (int i = 0; i < MAX_CACHE_ENTRIES; i++) { //ищем свободную
        if (cache_table[i] == NULL) {
            cur_ind = i;
            break;
        }
    }
    if (cur_ind == -1) { // если все заняты, ищем которую никто не читает и не качает и перезаписываем
        for (int i = 0; i < MAX_CACHE_ENTRIES; i++) {
            if (cache_table[i]->is_complete && cache_table[i]->ref_count == 0) {
                cleaner(cache_table[i]);
                cache_table[i] = NULL;
                cur_ind = i;
                break;
            }
        }
    }

    if (cur_ind == -1) { //все читают и пишут
        pthread_mutex_unlock(&cmutex);
        return NULL;
    }

    CacheEntry *entry = calloc(1, sizeof(CacheEntry));
    if (!entry) {
        pthread_mutex_unlock(&cmutex);
        return NULL;
    }

    strcpy(entry->url, url);
    strcpy(entry->host, host);
    strcpy(entry->port, port);
    strcpy(entry->path, path);

    pthread_mutex_init(&entry->mutex, NULL);
    pthread_cond_init(&entry->cond, NULL);
    entry->ref_count = 2;
    cache_table[cur_ind] = entry;

    pthread_t tid;
    if (pthread_create(&tid, NULL, fetcher_thread, entry) != 0) {
        cache_table[cur_ind] = NULL;
        cleaner(entry);
        pthread_mutex_unlock(&cmutex);
        return NULL;
    }
    pthread_detach(tid);
    pthread_mutex_unlock(&cmutex);
    return entry;

}

