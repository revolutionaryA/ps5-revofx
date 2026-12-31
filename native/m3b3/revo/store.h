/* SPDX-License-Identifier: GPL-3.0-or-later
 * One writer (resident event loop), one native producer. A pending request
 * is published by rename and consumed only after a successful commit. */
#pragma once
#include "settings.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/types.h>
#ifdef _WIN32
#include <windows.h>
#define RV_BINARY O_BINARY
#else
#define RV_BINARY 0
#endif
#define RV_ROOT "/data/viceFx"
#define RV_CONFIG "revo-settings.v3"
#define RV_REQUEST "revo-request.v3"
#define RV_PROCESSING "revo-processing.v3"

struct rv_record {
    uint32_t version, revision, ack, fields;
    struct rv_values values;
    uint32_t checksum;
};
static inline struct rv_record rv_initial(void) {
    struct rv_record r;
    memset(&r, 0, sizeof(r));
    r.version = 0x52560301u;
    r.fields = RV_FIELDS;
    r.values = rv_defaults();
    return r;
}
static inline uint32_t rv_checksum(const struct rv_record *r) {
    uint32_t a = 1, b = 0;
    const unsigned char *p = (const unsigned char *)r;
    for (size_t i = 0; i < sizeof(*r) - sizeof(r->checksum); ++i) {
        a = (a + p[i]) % 65521;
        b = (b + a) % 65521;
    }
    return a | (b << 16);
}
static inline int rv_path(char path[256], const char *root, const char *file) {
    const int n = snprintf(path, 256, "%s/%s", root, file);
    return n > 0 && n < 256;
}
/* 1 valid, 0 absent, -1 I/O or data error. Never overwrite a working snapshot on error. */
static inline int rv_read(const char *root, const char *file, struct rv_record *out) {
    char path[256];
    if (!rv_path(path, root, file)) return -1;
    const int fd = open(path, O_RDONLY | RV_BINARY);
    if (fd < 0) return errno == ENOENT ? 0 : -1;
    struct rv_record r;
    char extra;
    const int ok = read(fd, &r, sizeof(r)) == (ssize_t)sizeof(r) && read(fd, &extra, 1) == 0;
    close(fd);
    if (!ok || r.version != 0x52560301u || !r.fields || (r.fields & ~RV_FIELDS) ||
        (strcmp(file, RV_CONFIG) == 0 && r.fields != RV_FIELDS) ||
        !rv_valid(&r.values) || r.checksum != rv_checksum(&r)) return -1;
    *out = r;
    return 1;
}
static inline int rv_publish(const char *root, const char *file, struct rv_record r) {
    char path[256], tmp[264];
    if (!rv_path(path, root, file) || !rv_valid(&r.values) || !r.fields ||
        (r.fields & ~RV_FIELDS) || r.version != 0x52560301u) return 0;
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    r.checksum = rv_checksum(&r);
    const int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | RV_BINARY, 0600);
    if (fd < 0) return 0;
    const int ok = write(fd, &r, sizeof(r)) == (ssize_t)sizeof(r);
    const int closed = close(fd) == 0;
#ifdef _WIN32
    if (ok && closed && MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) return 1;
#else
    if (ok && closed && rename(tmp, path) == 0) return 1;
#endif
    unlink(tmp);
    return 0;
}
static inline int rv_commit(const char *root, struct rv_record *current, struct rv_values values,
                            uint32_t fields, uint32_t ack) {
    if (!rv_valid(&values) || !fields || (fields & ~RV_FIELDS)) return 0;
    struct rv_record next = *current;
    rv_merge(&next.values, &values, fields);
    next.ack = ack;
    ++next.revision;
    if (!rv_publish(root, RV_CONFIG, next)) return 0;
    *current = next;
    return 1;
}
static inline int rv_service(const char *root, struct rv_record *current) {
    /* Claim the file before publishing the ack. A subsequent edit can now
     * safely arrive while the resident is finishing this transaction. */
    char pending[256], busy[256];
    if (!rv_path(pending, root, RV_REQUEST) || !rv_path(busy, root, RV_PROCESSING)) return -1;
    struct rv_record req;
    int found = rv_read(root, RV_PROCESSING, &req);
    if (!found) {
        if (rename(pending, busy) != 0) return errno == ENOENT ? 0 : -1;
        found = rv_read(root, RV_PROCESSING, &req);
    }
    if (found != 1) {
        (void)unlink(busy);
        return -1;
    }
    if (req.ack == current->ack) {
        (void)unlink(busy);
        return 0;
    }
    uint32_t expected = current->ack + 1u;
    if (!expected) ++expected;
    if (req.ack != expected || req.revision > current->revision) {
        (void)unlink(busy);
        return -1;
    }
    if (!rv_commit(root, current, req.values, req.fields, req.ack)) return -1;
    (void)unlink(busy);
    return 1;
}
