# simple-protobuf

English | [简体中文](README_ZH.md)

A simplified variant of Google's ProtoBuf.

# format
A simple-protobuf file can be filled into a C struct directly, but no pointer is supported.

The sp file format is shown below.

```bash
[struct_len] + n*[[type][data_len][data]]
```

1. `type` is a variable-length unsigned 32-bit number indicating the aligned type length of each struct item.
2. `*_len` is a variable-length unsigned 32-bit number indicating the length of `*`.
3. `data` contains `data_len` bytes of the data.

# usage
You can read [tests/basic.c](tests/basic.c) to find out the detailed usage.

## Save a struct
### 1. Create items type length info array

This array has type `uint32_t`, which indicates the aligned length of each struct item. You should call `align_struct` to get that array.

### 2. Call set_pb to save

## Read into a struct

### 1. Open file

### 2. Call get_pb to read

The caller owns the returned allocation and must `free` it. All decoding APIs
reject truncated records, zero/oversized field spans and overflowing varints
instead of reading past a record or looping indefinitely. Failures set `errno`.
Records must have `1 < struct_len < MAX_SIMPLE_PB_STRUCT_LEN`; field spans must
sum exactly to the struct size. Payload bytes retain the producer's native
endianness, as in the original format.

Use `read_pb_into_s(fp, buffer, capacity)` for an existing buffer; `capacity`
includes `sizeof(simple_pb_t)`. An undersized buffer returns NULL/`ENOBUFS`
without writing to the buffer. The legacy `read_pb_into` cannot infer a C
allocation's size: its caller must first allocate at least `get_pb_len(fp)`
bytes and ensure the file does not change between the calls. Prefer the sized
API for all new code. Streams must be seekable.

## Locked file transactions (POSIX)

`_lock` denotes a **whole-file, read/modify/commit transaction**, not a lock taken
and dropped around one read or write:

```c
uint32_t fields[] = {sizeof(value.name), sizeof(value.count)};
simple_pb_lock_t *tx = open_pb_lock("data.sp", 1, fields, sizeof(value));
if (!tx) { perror("open"); return 1; }
size_t n = count_pb_lock(tx);
if (set_pb_lock(tx, n, &value) || commit_pb_lock(tx)) {
    close_pb_lock(tx);
    perror("commit");
    return 1;
}
close_pb_lock(tx);
```

- `open_pb_lock(path, create, schema, struct_len)` locks `path.lock` exclusively
  before reading and validates **all** records against the supplied field spans.
  `create != 0` permits a missing data file; only commit creates it. The schema
  array must contain positive spans summing exactly to `struct_len`.
- `get_pb_lock(tx, index)` returns a borrowed immutable record.
  `set_pb_lock(tx, index, target)` copies/replaces a record; `index == count`
  appends. `delete_pb_lock` removes a record and shifts subsequent indexes.
- `commit_pb_lock` writes a same-directory temporary file using `set_pb`, flushes
  and `fsync`s it, atomically renames it, then `fsync`s the directory. It retains
  the lock for further operations. A failure before rename preserves the old
  file. A failure after rename means the update is visible but crash durability
  is uncertain: do not blindly retry an increment.
- `release_pb_lock` releases the lock but keeps the snapshot for nonblocking
  output; mutation, commit and repeated release then fail with `EINVAL`.
  `close_pb_lock` frees the snapshot and releases any remaining lock. Closing
  without commit discards in-memory changes.

Use the same data path for every writer. Never delete/replace the `.lock` file
while processes are running. Data and lock files must be regular, without
symbolic/hard links, in a trusted writable directory, on a local filesystem
supporting `flock`, atomic rename and directory `fsync`. Permission bits are
preserved, not a different original owner. Run participants as the same user.
Do not mix these transactions with legacy raw writers or inode-based locks;
stop old processes before migrating. A killed writer may leave `.tmp.*` files,
which may be removed while all writers are stopped.

Transaction handles and borrowed snapshots are not independently thread-safe;
do not use one handle concurrently or inherit an active handle across `fork`.
The legacy stream APIs do not lock automatically. Application-level constraints
such as string termination, uniqueness and counter overflow remain the caller's
responsibility. Invalid transaction data is reported with its byte offset on
stderr, after releasing the lock.

# Build & Install

Requires CMake, a C99 compiler and a POSIX environment.

## Build

```sh
cmake -S . -B build
cmake --build build
```

Both the shared library (`libspb.so` / `libspb.dylib`) and static library
(`libspb.a`) are built in `Release` mode by default. Pass
`-DCMAKE_BUILD_TYPE=Debug` for debug symbols or `-DBUILD_TESTING=OFF` to skip
building test binaries.

## Test

```sh
ctest --test-dir build --output-on-failure
```

Pure C tests cover legacy serialization, bounded/malformed decoding, schema
validation, rollback, snapshot release and 16-process transactional increments.

## Install

Install to the default prefix (typically `/usr/local`):

```sh
sudo cmake --install build
```

Or install to a custom prefix without root privileges:

```sh
cmake --install build --prefix ~/.local
```

Installed layout (`GNUInstallDirs`):
- `<prefix>/include/simple_protobuf.h`
- `<prefix>/lib/libspb.so` (or `libspb.dylib`) and `<prefix>/lib/libspb.a` (`lib64` on multiarch systems)

Link with `-lspb` (e.g. `cc app.c -lspb`), or consume via CMake
`add_subdirectory` and link against `spb` (shared) or `spb_static` (static).
