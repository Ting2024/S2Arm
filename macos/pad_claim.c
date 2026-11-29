#include "pad_claim.h"

#include <ctype.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

enum { S2A_PAD_CLAIM_MAX = 32, S2A_PAD_CLAIM_KEY_MAX = 128 };

typedef struct {
    char key[S2A_PAD_CLAIM_KEY_MAX];
    int fd;
    int refcount;
} s2a_pad_claim_entry;

static pthread_mutex_t g_claim_mu = PTHREAD_MUTEX_INITIALIZER;
static s2a_pad_claim_entry g_claims[S2A_PAD_CLAIM_MAX];

static int is_hex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
}

void s2a_pad_claim_normalize(const char *raw, char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    out[0] = '\0';
    if (!raw || !*raw) return;

    char lower[512];
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)raw; *p && n + 1 < sizeof(lower); p++) {
        char ch = (char)tolower(*p);
        lower[n++] = (ch == ':') ? '-' : ch;
    }
    lower[n] = '\0';

    // 若字符串中包含 xx-xx-xx-xx-xx-xx（17 字符），优先提取这一段 6 字节 MAC 地址
    if (n >= 17) {
        for (size_t i = 0; i + 17 <= n; i++) {
            int ok = 1;
            for (int k = 0; k < 17; k++) {
                if ((k % 3) == 2) {
                    if (lower[i + k] != '-') { ok = 0; break; }
                } else if (!is_hex(lower[i + k])) {
                    ok = 0; break;
                }
            }
            if (ok) {
                size_t copy = out_sz - 1 < 17 ? out_sz - 1 : 17;
                memcpy(out, lower + i, copy);
                out[copy] = '\0';
                return;
            }
        }
    }

    size_t j = 0;
    for (size_t i = 0; i < n && j + 1 < out_sz; i++) {
        char ch = lower[i];
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_') {
            out[j++] = ch;
        }
    }
    out[j] = '\0';
}

static const char *claim_dir(void) {
    const char *env = getenv("S2A_PAD_CLAIM_DIR");
    return (env && *env) ? env : "/tmp/s2arm-pads";
}

static int open_and_lock(const char *key) {
    char clean[S2A_PAD_CLAIM_KEY_MAX];
    s2a_pad_claim_normalize(key, clean, sizeof(clean));
    if (!clean[0]) return -1;

    const char *dir = claim_dir();
    mkdir(dir, 0777);
    (void)chmod(dir, 0777);

    char path[512];
    int len = snprintf(path, sizeof(path), "%s/%s.lock", dir, clean);
    if (len < 0 || (size_t)len >= sizeof(path)) return -1;

    int fd = open(path, O_CREAT | O_RDWR | O_CLOEXEC, 0666);
    if (fd < 0) return -1;
    (void)chmod(path, 0666);
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int s2a_pad_claim_acquire(const char *key) {
    char clean[S2A_PAD_CLAIM_KEY_MAX];
    s2a_pad_claim_normalize(key, clean, sizeof(clean));
    if (!clean[0]) return 0;

    pthread_mutex_lock(&g_claim_mu);
    int free_idx = -1;
    for (int i = 0; i < S2A_PAD_CLAIM_MAX; i++) {
        if (g_claims[i].refcount > 0 && strcmp(g_claims[i].key, clean) == 0) {
            g_claims[i].refcount++;
            pthread_mutex_unlock(&g_claim_mu);
            return 1;
        }
        if (g_claims[i].refcount == 0 && free_idx < 0) free_idx = i;
    }
    if (free_idx < 0) {
        pthread_mutex_unlock(&g_claim_mu);
        return 0;
    }
    int fd = open_and_lock(clean);
    if (fd < 0) {
        pthread_mutex_unlock(&g_claim_mu);
        return 0;
    }
    snprintf(g_claims[free_idx].key, sizeof(g_claims[free_idx].key), "%s", clean);
    g_claims[free_idx].fd = fd;
    g_claims[free_idx].refcount = 1;
    pthread_mutex_unlock(&g_claim_mu);
    return 1;
}

int s2a_pad_claim_is_available(const char *key) {
    char clean[S2A_PAD_CLAIM_KEY_MAX];
    s2a_pad_claim_normalize(key, clean, sizeof(clean));
    if (!clean[0]) return 0;

    pthread_mutex_lock(&g_claim_mu);
    for (int i = 0; i < S2A_PAD_CLAIM_MAX; i++) {
        if (g_claims[i].refcount > 0 && strcmp(g_claims[i].key, clean) == 0) {
            pthread_mutex_unlock(&g_claim_mu);
            return 1;
        }
    }
    int fd = open_and_lock(clean);
    if (fd >= 0) {
        flock(fd, LOCK_UN);
        close(fd);
    }
    pthread_mutex_unlock(&g_claim_mu);
    return fd >= 0 ? 1 : 0;
}

void s2a_pad_claim_release(const char *key) {
    char clean[S2A_PAD_CLAIM_KEY_MAX];
    s2a_pad_claim_normalize(key, clean, sizeof(clean));
    if (!clean[0]) return;

    pthread_mutex_lock(&g_claim_mu);
    for (int i = 0; i < S2A_PAD_CLAIM_MAX; i++) {
        if (g_claims[i].refcount > 0 && strcmp(g_claims[i].key, clean) == 0) {
            g_claims[i].refcount--;
            if (g_claims[i].refcount <= 0) {
                if (g_claims[i].fd >= 0) {
                    flock(g_claims[i].fd, LOCK_UN);
                    close(g_claims[i].fd);
                }
                memset(&g_claims[i], 0, sizeof(g_claims[i]));
                g_claims[i].fd = -1;
            }
            break;
        }
    }
    pthread_mutex_unlock(&g_claim_mu);
}

void s2a_pad_claim_release_all(void) {
    pthread_mutex_lock(&g_claim_mu);
    for (int i = 0; i < S2A_PAD_CLAIM_MAX; i++) {
        if (g_claims[i].refcount > 0 && g_claims[i].fd >= 0) {
            flock(g_claims[i].fd, LOCK_UN);
            close(g_claims[i].fd);
        }
        memset(&g_claims[i], 0, sizeof(g_claims[i]));
        g_claims[i].fd = -1;
    }
    pthread_mutex_unlock(&g_claim_mu);
}
