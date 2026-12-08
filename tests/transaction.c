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
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "simple_protobuf.h"

typedef struct record {
    unsigned char tag[4];
    uint32_t count;
} record;

static char directory[PATH_MAX], path[PATH_MAX], lock_path[PATH_MAX];
static const uint32_t schema[] = {4, 4};
static pid_t children[16];

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s: %s\n", __FILE__, __LINE__, #x, strerror(errno)); \
    exit(EXIT_FAILURE); \
} } while (0)

static void cleanup(void) {
    size_t i;
    for (i = 0; i < 16; ++i) {
        if (children[i] > 0) {
            kill(children[i], SIGKILL);
            while (waitpid(children[i], NULL, 0) < 0 && errno == EINTR) {}
        }
    }
    if (*path && unlink(path) && errno != ENOENT) perror("remove test data");
    if (*lock_path && unlink(lock_path) && errno != ENOENT) perror("remove test lock");
    if (*directory && rmdir(directory)) perror("remove test directory");
}

static simple_pb_lock_t *open_tx(int create) {
    simple_pb_lock_t *tx = open_pb_lock(path, create, schema, sizeof(record));
    CHECK(tx);
    return tx;
}

static record get_record(simple_pb_lock_t *tx, size_t index) {
    record item;
    const simple_pb_t *pb = get_pb_lock(tx, index);
    CHECK(pb && pb->struct_len == sizeof(item));
    memcpy(&item, pb->target, sizeof(item));
    return item;
}

static void check_lifecycle(void) {
    struct stat before, after;
    errno = 0;
    CHECK(!open_pb_lock(path, 0, schema, sizeof(record)) && errno == ENOENT);
    CHECK(lstat(lock_path, &before) == -1 && errno == ENOENT);
    simple_pb_lock_t *tx = open_tx(1);
    CHECK(count_pb_lock(tx) == 0);
    record a = {{'a', 'b', 'c', 0}, 123}, b = {{'x', 0, 0, 0}, 0};
    CHECK(!set_pb_lock(tx, 0, &a));
    CHECK(!set_pb_lock(tx, 0, get_pb_lock(tx, 0)->target));
    CHECK(!set_pb_lock(tx, 1, &b));
    CHECK(count_pb_lock(tx) == 2);
    CHECK(set_pb_lock(tx, 3, &a) == -1 && errno == EINVAL);
    CHECK(delete_pb_lock(tx, 2) == -1 && errno == EINVAL);
    CHECK(!get_pb_lock(tx, 2) && errno == EINVAL);
    CHECK(!commit_pb_lock(tx));
    CHECK(!stat(path, &before));
    CHECK(!release_pb_lock(tx));
    CHECK(get_record(tx, 0).count == 123);
    CHECK(set_pb_lock(tx, 0, &b) == -1 && errno == EINVAL);
    CHECK(delete_pb_lock(tx, 0) == -1 && errno == EINVAL);
    CHECK(commit_pb_lock(tx) == -1 && errno == EINVAL);
    CHECK(release_pb_lock(tx) == -1 && errno == EINVAL);
    int fd = open(lock_path, O_RDWR);
    CHECK(fd >= 0 && !flock(fd, LOCK_EX | LOCK_NB));
    CHECK(!close(fd));
    close_pb_lock(tx);

    /* Pre-existing .sp file without a .lock file can still be opened with create == 0. */
    CHECK(!unlink(lock_path));
    tx = open_tx(0);
    CHECK(get_record(tx, 0).count == 123);
    b.count = UINT32_MAX;
    CHECK(!set_pb_lock(tx, 0, &b));
    close_pb_lock(tx);
    tx = open_tx(0);
    CHECK(get_record(tx, 0).count == 123);
    CHECK(!delete_pb_lock(tx, 0));
    CHECK(count_pb_lock(tx) == 1 && get_record(tx, 0).tag[0] == 'x');
    CHECK(!commit_pb_lock(tx));
    CHECK(!stat(path, &after) && before.st_ino != after.st_ino);
    close_pb_lock(tx);

    tx = open_tx(0);
    CHECK(count_pb_lock(tx) == 1 && get_record(tx, 0).count == 0);
    CHECK(!delete_pb_lock(tx, 0) && !commit_pb_lock(tx));
    close_pb_lock(tx);
    tx = open_tx(0);
    CHECK(!count_pb_lock(tx));
    close_pb_lock(tx);
}

static void check_serialization(void) {
    record item = {{'a', 0, 'b', 0}, 0x12345678};
    FILE *fp = tmpfile();
    CHECK(fp);
    CHECK(set_pb(fp, schema, sizeof(item), &item) == 2);
    CHECK(!fflush(fp) && !fseek(fp, 0, SEEK_SET));
    CHECK(get_pb_len(fp) == sizeof(simple_pb_t) + sizeof(item));
    CHECK(ftell(fp) == 0);
    simple_pb_t *pb = get_pb(fp);
    CHECK(pb && !memcmp(pb->target, &item, sizeof(item)));
    free(pb);
    CHECK(!fseek(fp, 0, SEEK_SET));
    unsigned char *buf = malloc(sizeof(simple_pb_t) + sizeof(item) + 16);
    size_t i;
    CHECK(buf);
    memset(buf, 0xa5, sizeof(simple_pb_t) + sizeof(item) + 16);
    CHECK(!read_pb_into_s(fp, (simple_pb_t *)buf, sizeof(simple_pb_t) + 1));
    CHECK(errno == ENOBUFS);
    for (i = 0; i < sizeof(simple_pb_t) + sizeof(item) + 16; ++i)
        CHECK(buf[i] == 0xa5);
    CHECK(!fseek(fp, 0, SEEK_SET));
    pb = read_pb_into_s(fp, (simple_pb_t *)buf, sizeof(simple_pb_t) + sizeof(item));
    CHECK(pb && !memcmp(pb->target, &item, sizeof(item)));
    for (i = sizeof(simple_pb_t) + sizeof(item);
         i < sizeof(simple_pb_t) + sizeof(item) + 16; ++i) CHECK(buf[i] == 0xa5);
    CHECK(!fseek(fp, 0, SEEK_SET));
    CHECK(read_pb_into(fp, (simple_pb_t *)buf));
    free(buf);
    CHECK(!fclose(fp));

    uint32_t lengths[2];
    CHECK(align_struct_into(sizeof(item), lengths, 2, &item.tag, &item.count));
    CHECK(lengths[0] == 4 && lengths[1] == 4);
    uint32_t *allocated = align_struct(sizeof(item), 2, &item.tag, &item.count);
    CHECK(allocated && !memcmp(lengths, allocated, sizeof(lengths)));
    free(allocated);
    CHECK(!align_struct(sizeof(item), 0));
    CHECK(!align_struct(sizeof(item), 1, NULL) && errno == EINVAL);
    CHECK(!align_struct_into(sizeof(item), lengths, 2, &item.count, &item.tag));
}

static void malformed(const unsigned char *data, size_t len) {
    size_t i;
    FILE *fp = fopen(path, "wb");
    CHECK(fp && fwrite(data, 1, len, fp) == len && !fclose(fp));
    fp = fopen(path, "rb");
    CHECK(fp && !get_pb(fp));
    CHECK(errno == EINVAL);
    CHECK(!fseek(fp, 0, SEEK_SET));
    simple_pb_t *buffer = malloc(sizeof(simple_pb_t) + sizeof(record));
    CHECK(buffer);
    CHECK(!read_pb_into_s(fp, buffer, sizeof(simple_pb_t) + sizeof(record)));
    CHECK(errno == EINVAL);
    free(buffer);
    CHECK(!fclose(fp));
    CHECK(!open_pb_lock(path, 0, schema, sizeof(record)));
    CHECK(errno == EINVAL);
    fp = fopen(path, "rb");
    CHECK(fp);
    for (i = 0; i < len; ++i) CHECK(fgetc(fp) == data[i]);
    CHECK(fgetc(fp) == EOF && !ferror(fp) && !fclose(fp));
}

static void check_malformed(void) {
    size_t i;
    const unsigned char bad[][16] = {
        {1}, {0x80, 0x80, 0x80, 0x80, 0x80},
        {0xff, 0xff, 0xff, 0xff, 0x10},
        {8, 0, 0}, {8, 9, 0}, {8, 4, 5, 'a', 'b', 'c', 'd', 'e'},
        {8, 4, 4, 'a', 'b'}, {8, 4, 0, 0x80},
        {8, 4, 0, 4, 4, 1}
    };
    const size_t sizes[] = {1, 5, 5, 3, 3, 8, 5, 4, 6};
    for (i = 0; i < sizeof(sizes) / sizeof(*sizes); ++i)
        malformed(bad[i], sizes[i]);
    const unsigned char valid[] = {8, 4, 1, 'a', 4, 1, 1};
    for (i = 1; i < sizeof(valid); ++i) malformed(valid, i);

    /* Generic decoding allows different layouts; the transaction checks its schema. */
    FILE *fp = fopen(path, "wb");
    const unsigned char wrong_schema[] = {8, 8, 0};
    CHECK(fp && fwrite(wrong_schema, 1, sizeof(wrong_schema), fp) == sizeof(wrong_schema));
    CHECK(!fclose(fp));
    CHECK(!open_pb_lock(path, 0, schema, sizeof(record)) && errno == EINVAL);
    uint32_t bad_schema[] = {0};
    CHECK(!open_pb_lock(path, 0, bad_schema, sizeof(record)) && errno == EINVAL);
    bad_schema[0] = 9;
    CHECK(!open_pb_lock(path, 0, bad_schema, sizeof(record)) && errno == EINVAL);
    CHECK(!open_pb_lock("", 1, schema, sizeof(record)) && errno == EINVAL);
    CHECK(!open_pb_lock("/", 1, schema, sizeof(record)) && errno == EINVAL);
    char sym_path[PATH_MAX], sym_lock[PATH_MAX];
    int n = snprintf(sym_path, sizeof(sym_path), "%s/symlink.sp", directory);
    CHECK(n > 0 && (size_t)n < sizeof(sym_path));
    n = snprintf(sym_lock, sizeof(sym_lock), "%s.lock", sym_path);
    CHECK(n > 0 && (size_t)n < sizeof(sym_lock));
    CHECK(!symlink(path, sym_path));
    struct stat st;
    CHECK(!open_pb_lock(sym_path, 0, schema, sizeof(record)) && errno == EINVAL);
    CHECK(lstat(sym_lock, &st) == -1 && errno == ENOENT);
    CHECK(!open_pb_lock(sym_path, 1, schema, sizeof(record)));
    CHECK(!unlink(sym_lock) && !unlink(sym_path));
    CHECK(!get_pb(NULL) && errno == EINVAL);
    CHECK(!get_pb_len(NULL) && errno == EINVAL);
    CHECK(!read_pb_into(NULL, NULL) && errno == EINVAL);
    CHECK(!read_pb_into_s(NULL, NULL, 0) && errno == EINVAL);
    CHECK(set_pb(NULL, schema, sizeof(record), valid) < 0 && errno == EINVAL);
    CHECK(!get_pb_lock(NULL, 0) && errno == EINVAL);
    CHECK(!count_pb_lock(NULL) && errno == EINVAL);
    CHECK(set_pb_lock(NULL, 0, valid) < 0 && errno == EINVAL);
    CHECK(delete_pb_lock(NULL, 0) < 0 && errno == EINVAL);
    CHECK(commit_pb_lock(NULL) < 0 && errno == EINVAL);
    CHECK(release_pb_lock(NULL) < 0 && errno == EINVAL);
    close_pb_lock(NULL);
}

static void check_concurrent(void) {
    size_t i;
    CHECK(!unlink(path));
    simple_pb_lock_t *tx = open_tx(1);
    record item = {{'c', 0, 0, 0}, 0};
    CHECK(!set_pb_lock(tx, 0, &item) && !commit_pb_lock(tx));
    close_pb_lock(tx);
    for (i = 0; i < 16; ++i) {
        pid_t pid = fork();
        CHECK(pid >= 0);
        if (!pid) {
            unsigned j;
            for (j = 0; j < 8; ++j) {
                simple_pb_lock_t *child_tx = open_pb_lock(path, 0, schema, sizeof(record));
                if (!child_tx) _exit(1);
                const simple_pb_t *pb = get_pb_lock(child_tx, 0);
                if (!pb) _exit(1);
                record value;
                memcpy(&value, pb->target, sizeof(value));
                ++value.count;
                int error = set_pb_lock(child_tx, 0, &value) || commit_pb_lock(child_tx);
                close_pb_lock(child_tx);
                if (error) _exit(1);
            }
            _exit(0);
        }
        children[i] = pid;
    }
    for (i = 0; i < 16; ++i) {
        int status;
        pid_t n;
        do { n = waitpid(children[i], &status, 0); } while (n < 0 && errno == EINTR);
        if (n > 0) children[i] = 0;
        CHECK(n > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }
    tx = open_tx(0);
    CHECK(get_record(tx, 0).count == 128);
    close_pb_lock(tx);
}

int main(void) {
    const char *tmp = getenv("TMPDIR");
    if (!tmp) tmp = "/tmp";
    int n = snprintf(directory, sizeof(directory), "%s/spb-test.XXXXXX", tmp);
    CHECK(n > 0 && (size_t)n < sizeof(directory));
    CHECK(mkdtemp(directory));
    n = snprintf(path, sizeof(path), "%s/records.sp", directory);
    CHECK(n > 0 && (size_t)n < sizeof(path));
    n = snprintf(lock_path, sizeof(lock_path), "%s.lock", path);
    CHECK(n > 0 && (size_t)n < sizeof(lock_path));
    CHECK(!atexit(cleanup));
    check_lifecycle();
    check_serialization();
    check_malformed();
    check_concurrent();
    CHECK(!unlink(path) && !unlink(lock_path) && !rmdir(directory));
    *path = *lock_path = *directory = '\0';
    puts("PASS serialization, bounded decoding, malformed records, transactions, rollback and concurrency");
    return EXIT_SUCCESS;
}
