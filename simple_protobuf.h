#ifndef _SIMPLE_PROTOBUF_H_
#define _SIMPLE_PROTOBUF_H_

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_SIMPLE_PB_STRUCT_LEN (1UL << 20)

struct simple_pb_t {
    uint32_t struct_len, real_len;
    char target[];
};
typedef struct simple_pb_t simple_pb_t;

simple_pb_t* get_pb(FILE* fp);

/* get_pb_len returns 0 on error */
uint32_t get_pb_len(FILE* fp);

/* Legacy: caller must allocate at least get_pb_len(fp) bytes before calling. */
simple_pb_t* read_pb_into(FILE* fp, simple_pb_t* spb);

/* capacity includes sizeof(simple_pb_t). Prefer this over the legacy unsized API. */
simple_pb_t* read_pb_into_s(FILE* fp, simple_pb_t* spb, size_t capacity);

long set_pb(FILE* fp, const uint32_t* items_len, uint32_t struct_len, const void* target);

typedef struct simple_pb_lock_t simple_pb_lock_t;

/* schema must contain positive field spans summing exactly to struct_len. */
simple_pb_lock_t* open_pb_lock(const char* path, int create,
                              const uint32_t* schema, uint32_t struct_len);
size_t count_pb_lock(const simple_pb_lock_t* tx);
/* Borrowed immutable record; invalidated by replacing/deleting it or closing tx. */
const simple_pb_t* get_pb_lock(const simple_pb_lock_t* tx, size_t index);
/* index == count appends; otherwise replaces. target is copied. */
int set_pb_lock(simple_pb_lock_t* tx, size_t index, const void* target);
int delete_pb_lock(simple_pb_lock_t* tx, size_t index);
/* Atomic durable commit; keeps the lock until release/close. */
int commit_pb_lock(simple_pb_lock_t* tx);
/* Releases the lock; keeps a read-only snapshot for output, disables mutations. */
int release_pb_lock(simple_pb_lock_t* tx);
/* Discards uncommitted changes, releases the lock, frees the snapshot. */
void close_pb_lock(simple_pb_lock_t* tx);

/* items_len = align_struct(uint32_t struct_size, uint32_t items_cnt, void* item_addr1, void* item_addr2...) */
uint32_t* align_struct(uint32_t struct_size, uint32_t items_cnt, ...);

/* items_len = align_struct_into(uint32_t struct_size, uint32_t* items_len, uint32_t items_cnt, void* item_addr1, void* item_addr2...) */
uint32_t* align_struct_into(uint32_t struct_size, uint32_t* items_len, uint32_t items_cnt, ...);

#ifdef __cplusplus
}
#endif

#endif
