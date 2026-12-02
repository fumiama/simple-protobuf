# simple-protobuf

[English](README.md) | 简体中文

Google ProtoBuf的简化变体。

# 数据格式
本程序生成的文件与C结构体一一映射，但该结构体不可包含指针，具体如下所示。

```bash
[struct_len] + n*[[type][data_len][data]]
```

1. `type` 是一个无符号 32 位变长数字，指明该项在结构体中对齐后实际占用的空间。
2. `*_len` 是一个无符号 32 位变长数字。
3. `data` 是 `data_len` 长度的数据。

# 用法
比较简单，详见 [tests/basic.c](tests/basic.c)。

## 保存结构体
### 1. 调用 align_struct 创建 items_len 数组

该数组由结构体所有项的`type`组成。

### 2. 调用 set_pb 保存


## 读入结构体

### 1. 打开文件

### 2. 调用 get_pb 读取

返回的内存由调用者 `free`。解码会校验截断、零字段跨度、越界长度及
varint 溢出，失败返回 NULL 并设置 `errno`。结构体长度须大于 1 且小于
`MAX_SIMPLE_PB_STRUCT_LEN`，所有字段跨度之和须等于结构体长度。
字段数据仍保持原格式的本机字节序。

建议使用 `read_pb_into_s(fp, buffer, capacity)` 读入已有缓冲区，容量包括
`sizeof(simple_pb_t)`；空间不足时返回 NULL/`ENOBUFS` 且不写入缓冲区。
旧的 `read_pb_into` 无法获知 C 分配的容量，调用者必须先通过 `get_pb_len`
分配足够空间，并确保两次调用间文件不变。流必须支持 seek。

## 带锁文件事务（POSIX）

`_lock` 接口保护完整的“读取—修改—提交”，不是单次调用锁：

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

- `open_pb_lock(path, create, schema, struct_len)` 先独占锁定 `path.lock`，
  再读取并严格校验整份文件。`schema` 是字段跨度数组，正数跨度之和必须
  等于 `struct_len`。`create` 非零允许文件不存在，只在提交时真正创建。
- `count_pb_lock` 获取记录数，`get_pb_lock(tx, index)` 获取只读借用记录；
  `set_pb_lock(tx, index, target)` 复制并替换记录，index 等于记录数时追加；
  `delete_pb_lock` 删除记录并前移后续索引。
- `commit_pb_lock` 使用原有 `set_pb` 写同目录临时文件，刷新并 fsync，
  原子 rename 后 fsync 目录。提交后仍持锁，直到 release/close。
  rename 前失败不改原文件；rename 后失败表示新内容已可见但断电持久性
  不确定，不能盲目重试递增。
- `release_pb_lock` 释放锁，保留只读快照供输出，之后不允许修改或提交。
  `close_pb_lock` 释放快照及剩余锁；未提交的修改直接丢弃。

所有写入者必须使用同一路径和同一协议，不要与旧版裸写入或数据 inode 锁
混用，升级前停止旧进程。运行期间不要删除或替换 `.lock` 文件。
数据与锁文件必须为无软/硬链接的普通文件，放在可信可写目录中，使用支持
flock、原子替换和目录 fsync 的本地文件系统，并以同一用户运行。
替换保留权限位，但不保留不同的原所有者。中断可能遗留 `.tmp.*` 文件，
只在所有写入者停止时清理。

同一事务句柄不支持并发线程访问，也不能在 fork 后继承使用。
旧的流 API 不会自动加锁。名称、字符串终止、唯一性及计数溢出等业务校验
仍由调用者负责。损坏文件的错误会在释放锁后输出到 stderr，包含字节偏移。

# 编译与安装

依赖 CMake、C99 编译器及 POSIX 环境。

## 编译

```sh
cmake -S . -B build
cmake --build build
```

默认以 `Release` 模式同时构建动态库（`libspb.so` / `libspb.dylib`）与静态库（`libspb.a`）。可通过 `-DCMAKE_BUILD_TYPE=Debug` 切换调试构建，或通过 `-DBUILD_TESTING=OFF` 跳过编译测试程序。

## 测试

```sh
ctest --test-dir build --output-on-failure
```

纯 C 测试覆盖旧序列化接口、有界解码、损坏记录、字段布局、事务回滚、
释放锁后快照读取及 16 进程递增竞争。

## 安装

安装至系统默认前缀（通常为 `/usr/local`）：

```sh
sudo cmake --install build
```

或安装至自定义目录（无需 root 权限）：

```sh
cmake --install build --prefix ~/.local
```

安装产物遵循 `GNUInstallDirs` 标准目录布局：
- 头文件：`<prefix>/include/simple_protobuf.h`
- 库文件：`<prefix>/lib/libspb.so`（macOS 下为 `libspb.dylib`）与 `<prefix>/lib/libspb.a`（部分 Linux 发行版为 `lib64`）

编译下游程序时直接链接 `-lspb`（如 `cc app.c -lspb`）；若通过 CMake `add_subdirectory` 引入本项目，可直接 `target_link_libraries` 链接 `spb`（动态库）或 `spb_static`（静态库）。
