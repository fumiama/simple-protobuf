#if !defined(__FreeBSD__) && !defined(__OpenBSD__) && !defined(__NetBSD__) && !defined(__DragonFly__)
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE 1
#endif
#ifndef _BSD_SOURCE
#define _BSD_SOURCE 1
#endif
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE 1
#endif
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include "simple_protobuf.h"

static int read_num(FILE *fp, uint32_t *value) {
    unsigned i;
    *value = 0;
    for (i = 0; i < 5; ++i) {
        int c = fgetc(fp);
        if (c == EOF) {
            if (!ferror(fp)) errno = EINVAL;
            return -1;
        }
        if (i == 4 && (c & 0xf0)) break;
        *value |= (uint32_t)(c & 0x7f) << (7 * i);
        if (!(c & 0x80)) return 0;
    }
    errno = EINVAL;
    return -1;
}

static int valid_size(uint32_t size) {
    if (size <= 1 || size >= MAX_SIMPLE_PB_STRUCT_LEN) {
        errno = EINVAL;
        return 0;
    }
    return 1;
}

static int read_body(FILE *fp, simple_pb_t *spb, long start,
                     const uint32_t *schema) {
    memset(spb->target, 0, spb->struct_len);
    uint32_t pos = 0;
    size_t field = 0;
    while (pos < spb->struct_len) {
        uint32_t span, len;
        if (read_num(fp, &span) || read_num(fp, &len)) return -1;
        if (!span || span > spb->struct_len - pos || len > span ||
            (schema && span != schema[field])) {
            errno = EINVAL;
            return -1;
        }
        if (fread(spb->target + pos, 1, len, fp) != len) {
            if (!ferror(fp)) errno = EINVAL;
            return -1;
        }
        pos += span;
        ++field;
    }
    long end = ftell(fp);
    if (end < 0) return -1;
    if (end < start || (unsigned long)(end - start) > UINT32_MAX) {
        errno = EOVERFLOW;
        return -1;
    }
    spb->real_len = (uint32_t)(end - start);
    return 0;
}

simple_pb_t *get_pb(FILE *fp) {
    if (!fp) {
        errno = EINVAL;
        return NULL;
    }
    long start = ftell(fp);
    uint32_t size;
    if (start < 0 || read_num(fp, &size) || !valid_size(size)) return NULL;
    simple_pb_t *spb = malloc(sizeof(*spb) + size);
    if (!spb) return NULL;
    spb->struct_len = size;
    if (read_body(fp, spb, start, NULL)) {
        int error = errno;
        free(spb);
        errno = error;
        return NULL;
    }
    return spb;
}

uint32_t get_pb_len(FILE *fp) {
    if (!fp) {
        errno = EINVAL;
        return 0;
    }
    long start = ftell(fp);
    uint32_t size;
    if (start < 0) return 0;
    int failed = read_num(fp, &size);
    int error = errno;
    if (fseek(fp, start, SEEK_SET)) return 0;
    if (failed) {
        errno = error;
        return 0;
    }
    return valid_size(size) ? (uint32_t)(size + sizeof(simple_pb_t)) : 0;
}

simple_pb_t *read_pb_into_s(FILE *fp, simple_pb_t *spb, size_t capacity) {
    if (!fp || !spb) {
        errno = EINVAL;
        return NULL;
    }
    long start = ftell(fp);
    uint32_t size;
    if (start < 0 || read_num(fp, &size) || !valid_size(size)) return NULL;
    if (capacity < sizeof(*spb) || size > capacity - sizeof(*spb)) {
        errno = ENOBUFS;
        return NULL;
    }
    spb->struct_len = size;
    return read_body(fp, spb, start, NULL) ? NULL : spb;
}

simple_pb_t *read_pb_into(FILE *fp, simple_pb_t *spb) {
    return read_pb_into_s(fp, spb, SIZE_MAX);
}

static int validate_schema(const uint32_t *items_len, uint32_t size, size_t *count) {
    if (!items_len || !valid_size(size)) {
        errno = EINVAL;
        return -1;
    }
    uint32_t pos = 0;
    *count = 0;
    while (pos < size) {
        uint32_t span = items_len[(*count)++];
        if (!span || span > size - pos) {
            errno = EINVAL;
            return -1;
        }
        pos += span;
    }
    return 0;
}

static int write_num(FILE *fp, uint32_t value) {
    do {
        unsigned char c = value & 0x7f;
        value >>= 7;
        if (value) c |= 0x80;
        if (fputc(c, fp) == EOF) return -1;
    } while (value);
    return 0;
}

long set_pb(FILE *fp, const uint32_t *items_len, uint32_t size, const void *target) {
    size_t count, i;
    if (!fp || !target) {
        errno = EINVAL;
        return -1;
    }
    if (validate_schema(items_len, size, &count)) return -1;
    if (write_num(fp, size)) return -1;
    const unsigned char *data = target;
    uint32_t pos = 0;
    for (i = 0; i < count; ++i) {
        uint32_t span = items_len[i], len = span;
        if (len > 1) while (len && !data[pos + len - 1]) --len;
        if (write_num(fp, span) || write_num(fp, len) ||
            fwrite(data + pos, 1, len, fp) != len) return -1;
        pos += span;
    }
    return (long)count;
}

static uint32_t *align_fields(uint32_t size, uint32_t *lengths, uint32_t count,
                              va_list args) {
    uint32_t i;
    if (!size || !lengths || !count || count > size) {
        errno = EINVAL;
        return NULL;
    }
    uintptr_t base = (uintptr_t)va_arg(args, void *);
    if (!base || size > UINTPTR_MAX - base) {
        errno = EINVAL;
        return NULL;
    }
    uintptr_t end = base + size, previous = base;
    for (i = 0; i + 1 < count; ++i) {
        uintptr_t next = (uintptr_t)va_arg(args, void *);
        if (next <= previous || next >= end) {
            errno = EINVAL;
            return NULL;
        }
        lengths[i] = (uint32_t)(next - previous);
        previous = next;
    }
    lengths[count - 1] = (uint32_t)(end - previous);
    return lengths;
}

uint32_t *align_struct(uint32_t size, uint32_t count, ...) {
    size_t bytes = (size_t)count * sizeof(uint32_t);
    if (!count || count > size || bytes / sizeof(uint32_t) != count) {
        errno = EINVAL;
        return NULL;
    }
    uint32_t *lengths = malloc(bytes);
    if (!lengths) return NULL;
    va_list args;
    va_start(args, count);
    uint32_t *result = align_fields(size, lengths, count, args);
    va_end(args);
    if (!result) {
        int error = errno;
        free(lengths);
        errno = error;
    }
    return result;
}

uint32_t *align_struct_into(uint32_t size, uint32_t *lengths, uint32_t count, ...) {
    va_list args;
    va_start(args, count);
    uint32_t *result = align_fields(size, lengths, count, args);
    va_end(args);
    return result;
}

struct simple_pb_lock_t {
    int lock_fd;
    int active;
    char *path;
    uint32_t struct_len;
    uint32_t *schema;
    simple_pb_t **items;
    size_t len, capacity;
    mode_t mode;
};

static char *with_suffix(const char *path, const char *suffix) {
    size_t len = strlen(path), extra = strlen(suffix);
    if (len > SIZE_MAX - extra - 1) {
        errno = ENAMETOOLONG;
        return NULL;
    }
    char *result = malloc(len + extra + 1);
    if (result) {
        memcpy(result, path, len);
        memcpy(result + len, suffix, extra + 1);
    }
    return result;
}

void close_pb_lock(simple_pb_lock_t *tx) {
    size_t i;
    if (!tx) return;
    int error = errno;
    if (tx->lock_fd >= 0) close(tx->lock_fd);
    for (i = 0; i < tx->len; ++i) free(tx->items[i]);
    free(tx->items);
    free(tx->schema);
    free(tx->path);
    free(tx);
    errno = error;
}

static int append_record(simple_pb_lock_t *tx, simple_pb_t *spb) {
    if (tx->len == tx->capacity) {
        size_t capacity = tx->capacity ? tx->capacity * 2 : 16;
        if (capacity < tx->capacity || capacity > SIZE_MAX / sizeof(*tx->items)) {
            errno = ENOMEM;
            return -1;
        }
        simple_pb_t **items = realloc(tx->items, capacity * sizeof(*items));
        if (!items) return -1;
        tx->items = items;
        tx->capacity = capacity;
    }
    tx->items[tx->len++] = spb;
    return 0;
}

simple_pb_lock_t *open_pb_lock(const char *path, int create,
                               const uint32_t *schema, uint32_t size) {
    size_t fields, path_len = path ? strlen(path) : 0;
    if (!path_len || path[path_len - 1] == '/') {
        errno = EINVAL;
        return NULL;
    }
    if (validate_schema(schema, size, &fields)) return NULL;
    simple_pb_lock_t *tx = calloc(1, sizeof(*tx));
    if (!tx) return NULL;
    char *lock_path = NULL;
    tx->lock_fd = -1;
    tx->mode = 0600;
    tx->struct_len = size;
    tx->path = strdup(path);
    tx->schema = malloc(fields * sizeof(*schema));
    if (!tx->path || !tx->schema) goto fail;
    memcpy(tx->schema, schema, fields * sizeof(*schema));
    lock_path = with_suffix(path, ".lock");
    if (!lock_path) goto fail;
    /* Renaming the data must not change the inode used for inter-process locking. */
    int lock_flags = O_RDWR | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC;
    struct stat st, lst;
    tx->lock_fd = open(lock_path, create ? (lock_flags | O_CREAT) : lock_flags, 0600);
    if (tx->lock_fd < 0 && !create && errno == ENOENT) {
        if (lstat(path, &st)) goto fail;
        if (!S_ISREG(st.st_mode) || st.st_nlink != 1) {
            errno = EINVAL;
            goto fail;
        }
        tx->lock_fd = open(lock_path, lock_flags | O_CREAT, 0600);
    }
    if (tx->lock_fd < 0 || fstat(tx->lock_fd, &st)) goto fail;
    if (!S_ISREG(st.st_mode) || st.st_nlink != 1) {
        errno = EINVAL;
        goto fail;
    }
    while (flock(tx->lock_fd, LOCK_EX)) {
        if (errno != EINTR) goto fail;
    }
    if (fstat(tx->lock_fd, &st)) goto fail;
    if (lstat(lock_path, &lst) || !S_ISREG(st.st_mode) || st.st_nlink != 1 ||
        !S_ISREG(lst.st_mode) || lst.st_dev != st.st_dev || lst.st_ino != st.st_ino) {
        errno = EINVAL;
        goto fail;
    }
    free(lock_path);
    lock_path = NULL;
    tx->active = 1;
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        if (create && errno == ENOENT) return tx;
        goto fail;
    }
    if (fstat(fd, &st)) {
        int error = errno;
        close(fd);
        errno = error;
        goto fail;
    }
    if (!S_ISREG(st.st_mode) || st.st_nlink != 1) {
        close(fd);
        errno = EINVAL;
        goto fail;
    }
    tx->mode = st.st_mode & 0777;
    FILE *fp = fdopen(fd, "rb");
    if (!fp) {
        int error = errno;
        close(fd);
        errno = error;
        goto fail;
    }
    for (;;) {
        long start = ftell(fp);
        if (start < 0) goto read_fail;
        int c = fgetc(fp);
        if (c == EOF) {
            if (!ferror(fp)) break;
            goto read_fail;
        }
        if (ungetc(c, fp) == EOF) {
            if (!ferror(fp)) errno = EIO;
            goto read_fail;
        }
        uint32_t disk_size;
        if (read_num(fp, &disk_size)) goto read_fail;
        if (disk_size != size) {
            errno = EINVAL;
            goto read_fail;
        }
        simple_pb_t *spb = malloc(sizeof(*spb) + size);
        if (!spb) goto read_fail;
        spb->struct_len = size;
        if (read_body(fp, spb, start, tx->schema) || append_record(tx, spb)) {
            int error = errno;
            free(spb);
            errno = error;
            goto read_fail;
        }
        continue;

read_fail: {
            int error = errno;
            fclose(fp);
            close_pb_lock(tx);
            fprintf(stderr, "Cannot read protobuf data at byte %ld in %s: %s.\n",
                    start, path, strerror(error));
            errno = error;
            return NULL;
        }
    }
    if (fclose(fp)) goto fail;
    return tx;

fail: {
        int error = errno;
        free(lock_path);
        errno = error;
        close_pb_lock(tx);
        return NULL;
    }
}

size_t count_pb_lock(const simple_pb_lock_t *tx) {
    if (!tx) {
        errno = EINVAL;
        return 0;
    }
    return tx->len;
}

const simple_pb_t *get_pb_lock(const simple_pb_lock_t *tx, size_t index) {
    if (!tx || index >= tx->len) {
        errno = EINVAL;
        return NULL;
    }
    return tx->items[index];
}

int set_pb_lock(simple_pb_lock_t *tx, size_t index, const void *target) {
    if (!tx || !tx->active || !target || index > tx->len) {
        errno = EINVAL;
        return -1;
    }
    simple_pb_t *spb = malloc(sizeof(*spb) + tx->struct_len);
    if (!spb) return -1;
    spb->struct_len = tx->struct_len;
    spb->real_len = 0;
    memcpy(spb->target, target, tx->struct_len);
    if (index == tx->len) {
        if (append_record(tx, spb)) {
            int error = errno;
            free(spb);
            errno = error;
            return -1;
        }
    } else {
        free(tx->items[index]);
        tx->items[index] = spb;
    }
    return 0;
}

int delete_pb_lock(simple_pb_lock_t *tx, size_t index) {
    if (!tx || !tx->active || index >= tx->len) {
        errno = EINVAL;
        return -1;
    }
    free(tx->items[index]);
    memmove(tx->items + index, tx->items + index + 1,
            (tx->len - index - 1) * sizeof(*tx->items));
    --tx->len;
    return 0;
}

int release_pb_lock(simple_pb_lock_t *tx) {
    if (!tx || !tx->active) {
        errno = EINVAL;
        return -1;
    }
    /* Keep an immutable snapshot for output without retaining the file lock. */
    if (close(tx->lock_fd)) {
        tx->lock_fd = -1;
        tx->active = 0;
        return -1;
    }
    tx->lock_fd = -1;
    tx->active = 0;
    return 0;
}

int commit_pb_lock(simple_pb_lock_t *tx) {
    if (!tx || !tx->active) {
        errno = EINVAL;
        return -1;
    }
    char *tmp = with_suffix(tx->path, ".tmp.XXXXXX");
    if (!tmp) return -1;
    const char *slash = strrchr(tx->path, '/');
    int dir_fd;
    if (!slash) {
        dir_fd = open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    } else {
        size_t dir_len = slash == tx->path ? 1 : (size_t)(slash - tx->path);
        char *dir = malloc(dir_len + 1);
        if (!dir) {
            free(tmp);
            return -1;
        }
        memcpy(dir, tx->path, dir_len);
        dir[dir_len] = '\0';
        dir_fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        free(dir);
    }
    if (dir_fd < 0) {
        free(tmp);
        return -1;
    }
    int fd = mkstemp(tmp), created = fd >= 0, result = -1;
    FILE *fp = NULL;
    size_t i;
    if (fd < 0) goto done;
    if (fcntl(fd, F_SETFD, FD_CLOEXEC)) {
        int error = errno;
        close(fd);
        errno = error;
        goto done;
    }
    fp = fdopen(fd, "wb");
    if (!fp) {
        int error = errno;
        close(fd);
        errno = error;
        goto done;
    }
    for (i = 0; i < tx->len; ++i) {
        if (set_pb(fp, tx->schema, tx->struct_len, tx->items[i]->target) < 0) goto done;
    }
    if (fflush(fp) || fchmod(fd, tx->mode) || fsync(fd)) goto done;
    if (fclose(fp)) {
        fp = NULL;
        goto done;
    }
    fp = NULL;
    if (rename(tmp, tx->path)) goto done;
    created = 0;
    if (fsync(dir_fd)) goto done;
    result = 0;

done: {
        int error = errno;
        if (fp) fclose(fp);
        if (created && unlink(tmp)) {
            perror("remove protobuf temporary file");
        }
        close(dir_fd);
        free(tmp);
        errno = error;
        return result;
    }
}
