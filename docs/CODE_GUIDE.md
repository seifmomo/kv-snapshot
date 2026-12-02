# Code Discussion & Viva Guide

**Project:** KV Snapshot — Atomic Key–Value Store in C  
**Team Lead:** Seif Eldin Mohamed  
**Purpose:** a study companion for discussing the C code with the doctor.

---

## 1. How to use this guide

Read sections 2–5 first: they give you the story and the reading order. Then use
the deep dives while the code is open. Section 10 contains 30 likely questions
with short answers. Section 11 lists small changes you can make live if the
doctor asks, “Can you show me how you would add…?”

The goal is not to memorise every line. The goal is to be able to point at a
file and say **what problem it solves, what the critical line is, and what
happens when it fails**.

---

## 2. The 60-second explanation

> KV Snapshot is an in-memory key–value store written in C99. Reads and writes
> are fast because the data lives in a hash map protected by a mutex. Durability
> is a separate, explicit operation: a snapshot. To create one, I clone the map
> under the mutex, serialise it into a binary file with a SHA-256 trailer, write
> it to a temporary file in the same directory, flush and `fsync`/`_commit` the
> file, rename it atomically to its final unique name, and on POSIX `fsync` the
> directory. To restore, I read the complete file, verify its magic, version,
> lengths, UTF-8, and checksum, build a **new** hash map, and only then swap it
> into the live store. If anything fails, the old snapshots and the live data are
> untouched. There is a web dashboard, a REST API, a CLI, and 78 test functions
> with 1,114 assertions, including disk-failure and corruption cases.

That is the whole project in one breath. Everything else is detail.

---

## 3. Twelve facts to know cold

1. The working data is a `KvMap` inside `KvStore`, using chained buckets and
   FNV-1a hashing.
2. One `KvsMutex` protects the map; disk I/O never happens under it.
3. A snapshot is a **full copy**, not a log.
4. The file magic is `KVSN`; the version is `1`.
5. All integers in the file are **big-endian**.
6. The last 32 bytes are SHA-256 of everything before them.
7. The temp file must be in the **same directory** as the final file.
8. `rename(2)` / `MoveFileEx` is the atomic publish; `fsync`/`_commit` is the
   durability barrier.
9. Restore validates **before** changing live state.
10. A failed restore cannot partially overwrite the store.
11. Two snapshots at once are serialised by the manager mutex.
12. The checksum detects corruption, not tampering or unauthorised access.

---

## 4. Reading order

If the doctor says “walk me through the code,” use this order:

1. `src/hashmap.c` — what the data is and how it is stored.
2. `src/store.c` — validation and the mutex boundary.
3. `src/snapshot.c` — how the map becomes bytes and how bytes become a file.
4. `src/platform.c` — the real `fsync` and rename calls.
5. `src/server.c` — how a request reaches the core.
6. `web/app.js` — how the dashboard calls the API.
7. `tests/test_failure.c` — how the safety claims are tested.

Do not start with HTML or CSS. Start with the data and the failure guarantees.

---

## 5. File-by-file walkthrough

### 5.1 `src/error.c/.h`, `src/util.c/.h`, `src/buffer.c/.h`

**What they own:** the small shared vocabulary used by every module.

`KvsError` contains a numeric code and a fixed message buffer. Every public
function returns `0` on success and `-1` on failure, and writes a human-readable
message into the error object. This avoids `errno` leaking into API responses and
keeps error handling consistent.

`buffer.c` is a growable byte buffer used by JSON output and HTTP responses. It
tracks `length` and `capacity`, grows geometrically, and always leaves room for a
terminating NUL. It checks for `size_t` overflow before growing.

`util.c` contains small helpers: case-insensitive ASCII comparison, suffix
checks, string duplication, and safe formatting. They are deliberately boring;
the interesting code is in the modules below.

**If asked “why not use a library like cJSON?”**  
The project is a systems-programming exercise. The JSON we accept is a small
subset, and writing the parser makes its limits and error handling visible. It
also keeps the dependency count at zero, which is one of the project's stated
requirements.

### 5.2 `src/hashmap.c/.h` — the data structure

**What it owns:** the map, its buckets, and the entry lifecycle.

Each `KvEntry` stores:

```c
char *key;
size_t key_length;
char *value;
size_t value_length;
uint64_t hash;
KvEntry *next;
```

The hash is FNV-1a over the key bytes. The table starts at 16 buckets and doubles
when `count + 1` would exceed 75% of the bucket count. Collisions are resolved by
chaining. Lookup compares the cached hash first, then the key length, then the
bytes:

```c
if (entry->hash == hash && entry->key_length == key_length &&
    memcmp(entry->key, key, key_length) == 0)
```

The cached hash makes a mismatch cheap. The length check prevents `memcmp` from
reading beyond a shorter key. The byte comparison is the final authority, so a
hash collision cannot return the wrong value.

`kvs_map_clone()` walks every bucket and inserts copies into a new map. It is
used for snapshots. The clone owns its own key/value allocations; freeing the
original map cannot invalidate the copy.

**If asked “why FNV-1a and not a cryptographic hash?”**  
The hash is only used for bucket selection inside memory. An attacker who can
choose keys can create collisions, but this is a local demo, not a hostile
multi-tenant service. FNV-1a is small, fast, and easy to explain. SHA-256 is used
where integrity matters: the snapshot trailer.

**If asked “what is the complexity?”**  
Average O(1) for get/set/delete, O(n) for clone and for listing. Worst case is
O(n) per operation if every key lands in one bucket. The 75% load factor and
doubling keep the average case healthy.

### 5.3 `src/store.c/.h` — validation and the mutex

**What it owns:** the public store API and the rules for valid data.

Limits:

```c
#define KVS_MAX_KEY_BYTES 256
#define KVS_MAX_VALUE_BYTES (64 * 1024)
#define KVS_MAX_ENTRIES 100000
```

Why bytes, not characters? A UTF-8 character can take several bytes. The file
format stores byte lengths, so the limits are expressed in bytes for consistency
between memory and disk.

`kvs_validate_key()` rejects:

- `NULL` or zero-length keys
- invalid UTF-8
- keys containing only whitespace
- control characters (code points below 32 and DEL)
- keys over 256 bytes

`kvs_validate_value()` rejects invalid UTF-8 and values over 64 KiB, but allows
the empty value. Values may contain control characters because they are data, not
identifiers.

`kvs_store_set()` validates outside the mutex, then locks, calls
`kvs_map_set()`, and unlocks. The `created` flag is computed inside the same
critical section, so two concurrent writers cannot both report “created” for the
same key.

`kvs_store_snapshot()` clones the map under the mutex. The clone is the
point-in-time guarantee.

`kvs_store_replace_all()` is the restore commit. It first builds a **private**
clean map from the incoming entries, validating every key and value. Only after
the whole map is clean does it lock the store, swap the `KvMap` structures, and
unlock. It then frees the old map outside the lock. A validation failure frees
the private map and leaves the live map untouched.

`kvs_store_items_sorted()` copies entries under the mutex, releases it, then
sorts the copy with `qsort`. The comparator is case-insensitive for ASCII and
falls back to byte comparison for ties. Sorting outside the lock keeps the
dashboard responsive.

**If asked “why not use a reader–writer lock?”**  
The critical sections are tiny (a hash lookup or a pointer swap). One mutex is
easier to reason about and avoids writer starvation or a custom implementation
bug. The project does not have a read-heavy workload that would justify the
complexity.

**If asked “why validate twice on restore?”**  
`kvs_snapshot_decode()` validates the file, and `kvs_store_replace_all()`
validates the map it is about to install. The second check is a defensive
boundary: even if another code path builds a map with invalid entries, the store
will not accept it. The cost is O(n) and only happens on restore.

### 5.4 `src/utf8.c/.h` — text validation

The project stores text as UTF-8 bytes. `kvs_utf8_validate()` walks the byte
sequence and rejects:

- stray continuation bytes
- overlong encodings
- surrogate code points
- code points above U+10FFFF
- truncated sequences

`kvs_utf8_decode()` returns one code point and the number of bytes used. The key
validator uses it to reject control characters. `kvs_utf8_all_whitespace()` is
used to reject keys such as `"   "`.

**If asked “why not just check for ASCII?”**  
The dashboard and API are expected to handle Arabic and emoji. The tests include
Arabic keys and values and an emoji value. Rejecting non-ASCII would make the
project less useful and would not match the documented API.

### 5.5 `src/sha256.c/.h` — the checksum

This is a direct FIPS 180-4 SHA-256 implementation: message schedule, compression
function, and a streaming context. It is exercised by the snapshot round-trip,
corruption, and truncation tests, and follows the FIPS 180-4 definition.

The snapshot code hashes the body once and compares the 32-byte digest with a
byte-by-byte XOR accumulation:

```c
difference |= digest[i] ^ stored[i];
```

This avoids an early exit on the first differing byte. In a local project the
timing difference is not a realistic attack, but the pattern is correct and easy
to explain.

**If asked “why SHA-256 and not CRC32?”**  
CRC32 is enough for accidental bit flips and is smaller/faster. SHA-256 has a
standard definition, is available in the project without a dependency, and has
no collision concerns at this scale. The trade-off is a 32-byte trailer instead
of 4 bytes. At this project's scale, the cost is irrelevant.

**If asked “does the checksum cover the checksum?”**  
No. It covers the header and all entries. The trailer is the digest itself.

**If asked “can an attacker modify the file?”**  
Yes, and recompute the checksum. It is not a MAC or signature. The threat model
is accidental corruption, not malicious tampering.

### 5.6 `src/snapshot.c` — the format

**What it owns:** bytes, checksum, file naming, manager operations, safe restore.

Header layout:

```text
offset 0   4 bytes   'K','V','S','N'
offset 4   1 byte    version = 1
offset 5   3 bytes   zero padding
offset 8   4 bytes   entry count, big-endian
offset 12  ...       entries
last 32    ...       SHA-256 of everything before
```

Each entry:

```text
2 bytes  key length, big-endian
4 bytes  value length, big-endian
N bytes  key
M bytes  value
```

`kvs_snapshot_encode()`:

1. checks the entry count against `KVS_MAX_ENTRIES`;
2. validates every entry;
3. collects pointers and sorts them by key bytes;
4. computes the total size with overflow checks;
5. writes the header;
6. writes each entry header and its bytes;
7. hashes the body and appends the digest.

`kvs_snapshot_decode()`:

1. checks the minimum size;
2. splits the last 32 bytes;
3. compares SHA-256;
4. checks magic, version, and entry count;
5. walks entries with an explicit offset;
6. bounds-checks every length before reading;
7. validates UTF-8 and the store's key/value rules;
8. rejects duplicates and trailing bytes;
9. returns a new map.

Why check the checksum before parsing lengths? If a length field is corrupted,
using it before verification could cause a huge allocation or a misleading
error. The checksum is the cheapest complete integrity gate.

Why sort keys? Deterministic output makes tests stable, makes two equal stores
produce equal files, and makes the format easier to inspect.

**If asked “why big-endian?”**  
It is the network byte order convention and makes the format independent of the
machine's native endianness. The code reads and writes each byte explicitly, so
there is no `struct` padding or alignment dependency.

**If asked “what if the entry count is huge?”**  
The decoder rejects counts above 100,000 before allocating anything. The encoder
also rejects maps above that limit. A corrupted count cannot cause an unbounded
allocation.

### 5.7 `src/platform.c` — the atomic writer

This is the file the doctor should see for the operating-system content.

The critical sequence:

```c
file = fopen(temporary, "wb");
if (fwrite(data, 1, length, file) != length) { ... }
if (fflush(file) != 0) { ... }
if (fsync_file(file) != 0) { ... }
if (fclose(file) != 0) { ... }

/* Windows: MoveFileExA(temp, final, REPLACE_EXISTING | WRITE_THROUGH) */
/* POSIX:   rename(temp, final) */

kvs_platform_fsync_dir(directory, err);
```

`fsync_file()` is `_commit(_fileno(file))` on Windows and `fsync(fileno(file))`
on POSIX. `fclose()` is checked because a delayed write error can be reported at
close time.

Why `fflush()` before `fsync()`? The C standard library has its own buffer.
`fsync` works on the descriptor, so the data must be pushed from the stdio
buffer to the operating system first.

Why `rename` rather than opening the final path? The final path is never opened
for writing. It appears only after a complete, synchronised temp file exists.
That is the central safety property.

Why same directory? A rename across filesystems is not atomic; the OS may
implement it as copy + delete. Keeping the temp file beside the target avoids
that.

Why remove the temp on failure? A failed snapshot should not leave a misleading
partial file. The cleanup is best-effort; if removal also fails, the startup
cleanup catches it later.

**If asked “what if the process dies between write and rename?”**  
The old snapshot is untouched. A `.tmp` file may remain; the manager deletes
`*.tmp` on startup. It is never treated as a valid snapshot.

**If asked “what if the process dies after rename?”**  
The new file is complete because `fsync` completed before the rename. Older
snapshots remain untouched; the new one is a complete snapshot.

**If asked “what if power is lost after rename but before directory fsync?”**  
On POSIX, the new directory entry may or may not survive. Either outcome is
safe: older snapshots remain, and if the new name exists it is a complete file.
There is never a half-file. On Windows, the directory `fsync` is skipped, which
is documented.

### 5.8 `kvs_snapshot_manager_*` — names, locks, and restore

`snapshot_name_valid()` rejects anything that is not a plain file name ending in
`.kvs`:

```c
strchr(name, '/') != NULL ||
strchr(name, '\\') != NULL ||
strchr(name, ':') != NULL ||      /* Windows drive or stream */
!kvs_ends_with(name, ".kvs")
```

It also rejects the bare suffix `.kvs`, `.` and `..`. This prevents path
traversal and Windows-specific escapes.

`create()`:

- takes the manager mutex;
- clones the store;
- generates a UTC timestamp name;
- writes atomically;
- reads the final size and modification time;
- returns metadata.

The manager mutex serialises create and restore. It is separate from the store
mutex: the store mutex protects the map, the manager mutex protects the snapshot
operation and directory.

`restore()`:

- takes the manager mutex;
- validates the name;
- checks that the path is a regular file;
- reads and fully parses it;
- calls `kvs_store_replace_all()`;
- returns metadata.

The live store is not touched until `replace_all()`; if reading or parsing fails,
the error propagates and the live store remains exactly as it was.

`list()` reads only the 12-byte header to fill the dashboard. The full checksum
is verified on restore. It sorts by parsed timestamp and collision counter, with
the file modification time as a fallback for names that do not match the pattern.

**If asked “why not hold the store mutex during restore?”**  
Validation can take time proportional to the file size. Holding the store mutex
would block every read and write. The code validates into a new map and swaps
only at the end. A write that occurs during validation is overwritten by the
snapshot at the swap; that is the documented semantics of a rollback.

**If asked “why parse the name instead of trusting the modification time?”**  
The name is generated by our own code and contains a UTC timestamp with
microseconds. Sorting by name is stable and independent of filesystem timestamp
resolution. Modification time is only a fallback for files copied in manually.

### 5.9 `src/json.c/.h` — the request body parser

The API accepts a small JSON object: string fields, plus ignored nested values.
The parser is bounded by the body length and does not use recursion without a
limit.

It supports:

- object keys and string values
- standard escapes (`\"`, `\\`, `\/`, `\b`, `\f`, `\n`, `\r`, `\t`)
- `\uXXXX` escapes, including surrogate pairs
- nested objects/arrays/numbers/literals, which are skipped for fields we do not
  use
- duplicate keys, where the last value wins

It rejects:

- truncated input
- trailing garbage
- malformed escapes
- lone surrogates
- invalid UTF-8
- control characters inside strings

`kvs_json_append_string()` escapes output strings. It emits `\"`, `\\`, and
control characters as `\u00XX`, and passes valid UTF-8 through unchanged. This is
what keeps the dashboard safe when a value contains quotes or angle brackets.

**If asked “why not accept arbitrary JSON?”**  
The API only needs a few string fields. A smaller grammar is easier to validate
and has fewer edge cases. Nested values are skipped so a client can send extra
metadata without breaking the request.

**If asked “why is the last duplicate key used?”**  
That matches common JSON parser behaviour and is documented in the tests. The
important point is that the parser is deterministic, not that it rejects every
ambiguous document.

### 5.10 `src/server.c/.h` — the API

The server is a hand-written HTTP/1.1 implementation. A listener thread accepts
connections; each connection gets a worker thread. The request parser enforces:

- request line and header size (16 KiB)
- `Content-Length` body size (2 MiB)
- exact body read
- method/path parsing
- URL decoding for keys

Routing is explicit:

```c
if (strcmp(path, "/api/health") == 0) { ... }
if (strcmp(path, "/api/status") == 0) { ... }
...
```

No framework, no hidden magic. A reader can see every route in one file.

The error boundary maps project errors to HTTP:

- `KVS_ERR_VALIDATION` → 400
- `KVS_ERR_NOT_FOUND` → 404
- `KVS_ERR_CORRUPT` → 422
- `KVS_ERR_WRITE` → 500 `snapshot_write_error`
- `KVS_ERR_IO` → 500 `snapshot_error`
- unexpected → 500 `internal_error`

Static serving uses a fixed allow-list of dashboard files. There is no generic
“serve any path under the project” handler, which avoids directory traversal.
The dashboard gets a Content-Security-Policy that allows only same-origin scripts
and styles.

**If asked “why not a web framework?”**  
The project is a systems-programming exercise; the standard library and raw
sockets keep the dependency count at zero and make the HTTP layer visible. A
framework would be fine in production, but it would hide the request/response
mechanics we are studying.

**If asked “is the API secure?”**  
It binds to localhost by default, has no authentication, no TLS, and no CORS
opening. It is a local demo, not a public service. The input limits and path
checks defend against malformed local requests; they are not a substitute for
authentication.

### 5.11 `web/app.js` — the dashboard

The dashboard is a client of the API, not a second implementation. It:

- loads status, entries, and snapshots in parallel;
- renders rows with `document.createElement` and `textContent`;
- uses a `<dialog>` for add/edit and confirmation;
- shows errors from the API in a banner and toast;
- logs session actions in the activity panel.

Why `textContent` instead of `innerHTML`? A value such as
`<img src=x onerror=...>` is data, not markup. `textContent` escapes it. This is
the simplest defence against stored XSS.

The snapshot list uses the `valid` flag from the server. If the header is
unreadable, the restore button is disabled. The server still performs full
checksum validation on every restore.

### 5.12 `src/cli.c` — the terminal client

The CLI parses a line into tokens, supports single and double quotes, and calls
the same `KvStore` and `KvSnapshotManager`:

```text
set greeting "hello from the CLI"
```

There is no duplicate storage logic. It is useful for a projector demo and for
testing the core without HTTP.

### 5.13 `src/main.c` — startup and options

`main()` chooses `serve`, `cli`, `version`, or `help`. Serve options are parsed
with explicit string comparisons and range checks. `--port 0` lets the operating
system choose a free port, which the tests use. `--demo` seeds six sample
entries only when they are absent. `--load-latest` restores before the server
starts.

The server prints its data directory, entry count, snapshot count, and dashboard
URL before blocking in `kvs_server_serve()`. A Ctrl+C handler sets a stop flag,
closes the listener, and lets the process shut down cleanly.

---

## 6. Concurrency: what is protected by what

| Shared resource | Lock | Held during disk I/O? |
| --- | --- | --- |
| `KvStore.map` | `KvStore.lock` | No |
| Snapshot create/restore sequence | `KvSnapshotManager.lock` | Yes (intentionally serialised) |
| HTTP request parsing | none (per-connection thread) | No |
| Server log output | `KvsServer.log_lock` | No |
| Active connection count | `KvsServer.connection_lock` | No |

Two snapshots at once: the manager mutex serialises them, so each gets a unique
name and a complete file. A snapshot and a write: the clone takes the store
mutex briefly, then the writer can continue while the file is encoded. A restore
and a write: the restore validates outside the store mutex; the final swap is
atomic. Writes that complete during validation are rolled back by the swap, which
is the documented restore semantics.

**If asked “can the server deadlock?”**  
The lock order is always manager → store, and no code takes the store mutex and
then the manager mutex. The store mutex is released before any file I/O. The
connection count uses a separate mutex and never nests with the store mutex.

---

## 7. The file format on one page

```text
+--------------------------------------------------------------+
| 'K' 'V' 'S' 'N' | 01 | 00 00 00 | entry count (4 bytes BE)   |
+--------------------------------------------------------------+
| key length (2 BE) | value length (4 BE) | key | value       |
| key length (2 BE) | value length (4 BE) | key | value       |
| ...                                                          |
+--------------------------------------------------------------+
| SHA-256 of every byte above (32 bytes)                       |
+--------------------------------------------------------------+
```

The reader checks the checksum first. Then it checks magic, version, count, and
each entry's lengths. It rejects duplicate keys and trailing bytes. The result is
a new `KvMap`; the live store is not touched until the swap.

---

## 8. The atomic write protocol on one page

```text
1. clone the map under the store mutex
2. encode the clone into a byte buffer
3. fopen("snap-....kvs.tmp", "wb") in the snapshot directory
4. fwrite + fflush
5. fsync(file) on POSIX / _commit(file) on Windows
6. fclose and check the result
7. rename(temp, final) / MoveFileEx(temp, final)
8. fsync(directory) on POSIX
```

Failure at any step removes the temp file and returns an error. The old
snapshots are never opened for writing. The final name appears only after a
complete, synchronised file exists.

---

## 9. The restore protocol on one page

```text
1. validate the file name (plain name, .kvs suffix, no separators)
2. confirm it is a regular file
3. read the entire file
4. verify SHA-256
5. check magic, version, entry count
6. bounds-check each entry header and payload
7. validate UTF-8 and key/value limits
8. reject duplicate keys and trailing bytes
9. build a new KvMap
10. lock the store, swap the map, unlock, free the old map
```

Any failure before step 10 leaves the live map exactly as it was.

---

## 10. Thirty likely questions

1. **What is the project in one sentence?**  
   An in-memory key–value store in C whose durability comes from atomic,
   checksummed snapshot files.

2. **Why C?**  
   The assignment requires it, and it exposes the operating-system primitives:
   memory, file descriptors, `fsync`, rename, threads, and sockets.

3. **Why a hash map?**  
   Average O(1) lookup and update, simple to implement, and easy to clone for a
   consistent snapshot.

4. **Why FNV-1a?**  
   Fast, small, and sufficient for in-memory bucket selection. SHA-256 is used
   for integrity, not bucket selection.

5. **What happens on a hash collision?**  
   Entries chain in the same bucket. Lookup compares hash, length, and bytes, so
   the correct entry is still found.

6. **Why a mutex instead of atomics?**  
   The operations are compound (lookup + insert + count update). A mutex makes
   the whole operation atomic and is easier to prove correct.

7. **Why clone the map for a snapshot?**  
   To get a consistent point in time without holding the store mutex during
   encoding and disk I/O.

8. **Why not hold the store mutex for the whole snapshot?**  
   It would block every read and write while the file is written. The clone is
   O(n), the disk write is much slower.

9. **Why a temp file?**  
   Writing directly to the final name would destroy the old snapshot if the
   process crashed halfway through.

10. **Why the same directory?**  
    Rename is atomic only within one filesystem. A cross-filesystem rename may be
    implemented as copy + delete.

11. **Why `fsync` the file before rename?**  
    To ensure the new file's contents are on stable storage before the name is
    published.

12. **Why `fsync` the directory on POSIX?**  
    To make the rename itself durable across a power loss.

13. **What happens on Windows?**  
    `_commit` synchronises the file; `MoveFileExA` with `MOVEFILE_WRITE_THROUGH`
    publishes the name. Directory `fsync` is not available, so that step is
    skipped and documented.

14. **What if the disk is full?**  
    The write or `fsync` fails, the temp file is removed, the old snapshot and
    live store remain, and the API returns 500.

15. **What if the process crashes mid-write?**  
    The old snapshot remains. A `.tmp` file may remain and is removed on the next
    manager startup.

16. **What if the process crashes during rename?**  
    The filesystem guarantees the final name is either absent or points to a
    complete file. There is no half-renamed state.

17. **Why SHA-256?**  
    It detects accidental corruption with a standard, well-understood algorithm.
    It is not a signature.

18. **Why verify the checksum before parsing?**  
    Corrupted length fields must not be trusted. The checksum rejects the file
    before any length is used.

19. **What stops a huge allocation from a corrupt count?**  
    The decoder rejects counts above 100,000 before allocating the map.

20. **What stops a length from reading past the file?**  
    Every entry length is checked against the remaining body size before the
    pointer advances.

21. **Why reject duplicate keys?**  
    A valid snapshot is produced from a map, which cannot contain duplicates.
    Rejecting them makes the format unambiguous.

22. **Why reject trailing bytes?**  
    They indicate a malformed or concatenated file. The format defines exactly
    one snapshot per file.

23. **Why build a new map on restore?**  
    To avoid partial mutation of live state if parsing fails. The old map is
    freed only after the swap.

24. **Is restore a merge?**  
    No. It is a rollback: the live state becomes exactly the snapshot state.

25. **What happens to writes during restore validation?**  
    They are discarded by the final swap. That is the documented semantics of
    “replace the live state with this snapshot.”

26. **Why validate names instead of using the path directly?**  
    To prevent `../`, absolute paths, Windows drive letters, and alternate data
    streams from escaping the snapshot directory.

27. **Why is the HTTP server hand-written?**  
    To keep the dependency count at zero and make request parsing, limits, and
    error mapping visible. It is not a general-purpose server.

28. **How is the dashboard protected from XSS?**  
    User values are inserted with `textContent`, not `innerHTML`, and the server
    sets a restrictive Content-Security-Policy.

29. **What do the failure tests actually prove?**  
    That injected write/fsync/rename/read failures leave the previous snapshot
    bytes and the live store unchanged, and that concurrent creates are
    serialised and valid.

30. **What do the tests not prove?**  
    They do not physically cut power. True power-loss testing needs a
    fault-injecting filesystem or hardware. The protocol follows the documented
    ordering rules, but that empirical test is outside the project scope.

---

## 11. Live modifications you can make

If the doctor asks you to extend the code, these are small, safe changes:

1. **Add a `count` command to the CLI.** Call `kvs_store_count()` and print the
   result. It needs no new storage logic.
2. **Add a `--version` flag to serve.** It already exists as
   `kv-snapshot version`; add a branch in `parse_serve_options()`.
3. **Change the value limit.** Update `KVS_MAX_VALUE_BYTES` in `store.h` and the
   corresponding test boundary. The format already stores a 4-byte length.
4. **Add a new API field.** For example, return `"created_at"` in
   `/api/status`; format it with the existing UTC helper.
5. **Add a `DELETE /api/snapshots/{name}` route.** Validate the name with the
   existing `snapshot_name_valid()` logic, remove the file, and return JSON. Be
   explicit that deletion is not part of the original contract.
6. **Add a snapshot retention policy.** After a successful create, list files and
   remove the oldest beyond N. Do it under the manager mutex.
7. **Add a second checksum algorithm.** Put it behind a format version 2; never
   change the meaning of version 1 files.
8. **Add a test for a new failure hook.** Follow the pattern in
   `tests/test_failure.c`: set the environment variable, call the operation,
   assert the error, clear the variable, and assert the old state is intact.

Do not make a live change that weakens the ordering: never write directly to the
final snapshot name, and never skip validation before the swap.

---

## 12. Demo path for the code discussion

1. Open `src/hashmap.c` and show `KvEntry` and the lookup comparison.
2. Open `src/store.c` and show validation, the mutex, and the clone.
3. Open `src/snapshot.c` and show the header layout and `kvs_snapshot_encode()`.
4. Open `src/platform.c` and show the write → flush → fsync → rename sequence.
5. Open `src/snapshot.c` again and show `kvs_snapshot_decode()` bounds checks.
6. Open `src/store.c` and show `kvs_store_replace_all()`.
7. Open `src/server.c` and show one route and the error mapping.
8. Open `tests/test_failure.c` and show one injected failure.
9. Run `mingw32-make test` and point at the final assertion count.

---

## 13. Traps to avoid in the discussion

- Do not say “the data is saved automatically.” A snapshot is explicit.
- Do not say “rename is atomic everywhere.” It is atomic within one filesystem.
- Do not say “the checksum is encryption.” It detects accidental corruption.
- Do not say “the mutex makes the file write atomic.” The mutex protects memory;
  the file protocol provides the durability guarantee.
- Do not say “the snapshot is a backup.” It is a point-in-time copy in the same
  directory; a real backup would be on another device.
- Do not claim the tests prove power-loss safety. They prove the code handles
  injected I/O errors and follows the intended ordering.

---

## 14. Quick reference

| Item | Value |
| --- | --- |
| Language | C99 |
| Build | `mingw32-make` / `make` |
| Binary | `kv-snapshot.exe` / `kv-snapshot` |
| Dashboard | <http://127.0.0.1:8080> |
| Snapshot magic | `KVSN` |
| Format version | 1 |
| Checksum | SHA-256, 32-byte trailer |
| Key limit | 256 UTF-8 bytes |
| Value limit | 64 KiB |
| Entry limit | 100,000 per snapshot |
| Tests | 78 functions, 1,114 assertions |
| Test command | `mingw32-make test` |
| Report | `docs/KV-Snapshot-Project-Report.pdf` |
