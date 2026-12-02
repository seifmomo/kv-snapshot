# Abstract

This report presents **KV Snapshot**, a small key–value store written in **C99**
that keeps its working data in memory and persists it through explicitly created,
checksummed snapshot files. The project focuses on one systems-programming
question: how can a program replace a complete data file without leaving a
half-written file if the process crashes, the disk fills, or the machine loses
power?

The implementation answers that question with a strict write protocol: copy the
store under a mutex, serialize the copy, write it to a temporary file in the same
directory, flush and synchronise the file, atomically rename it to its final
unique name, and (on POSIX) `fsync` the directory. Restore performs the reverse
carefully: read the complete file, verify magic bytes, version, lengths, UTF-8
encoding, and a SHA-256 trailer, build a new hash map, and only then swap it into
the live store. A failed restore never changes live data.

The project includes a thread-safe in-memory store, a binary snapshot format, a
REST API served by a hand-written HTTP/1.1 server, a browser dashboard, an
interactive CLI, and **78 automated test functions containing 1,114 assertions**.
The suite covers disk-full and rename failures, corruption, truncation,
concurrency, and path traversal. The program has no third-party runtime
dependencies and builds on Windows with MinGW and on Linux/macOS with a standard
C toolchain.

# 1. Introduction

## 1.1 Problem

In-memory key–value stores are fast because they avoid disk access on every
operation. That speed creates a durability problem: when the process exits, the
data is gone. A common solution is to periodically write the complete state to a
file. The difficult part is not writing bytes; it is writing them **safely**.

A naïve implementation opens the target file and writes over it. If the process
is killed halfway through, the only copy of the data is now truncated and the
old version has already been destroyed. This project avoids that trap in two
ways. Every snapshot gets a new timestamped name, and a new name is published
only by an atomic rename after the file is complete. Existing snapshots are never
opened for writing, so they cannot be damaged by a failed new snapshot.

The project must therefore provide two guarantees:

1. **Consistency:** a snapshot represents one point in time, even if other
   threads are writing while the snapshot is created.
2. **Failure isolation:** a failed snapshot or restore must not damage the
   previous valid snapshot or the live in-memory state.

## 1.2 Objectives

- Implement a thread-safe in-memory key–value store in C with create, read,
  update, delete, and list operations.
- Define a documented binary snapshot file format with a magic number, version,
  entry count, length-prefixed entries, and an integrity checksum.
- Write snapshots with an atomic replacement protocol using real operating-system
  calls.
- Restore only after complete validation, with no partial state changes.
- Expose the store through a REST API and an understandable graphical interface.
- Test normal behaviour and failure behaviour, not only the “happy path”.
- Produce documentation that allows every team member to explain the design.

## 1.3 Scope

The system is a single-process, local application. It does not implement user
accounts, network authentication, TLS, replication, or a query language. Those
are explicit non-goals: adding them would hide the operating-system ideas that
the project is meant to demonstrate. The server binds to `127.0.0.1` by default
and is intended for local use and demonstration.

# 2. Background

## 2.1 Memory versus durability

A hash map gives average O(1) lookup and update. It is ideal for the working
set, but it exists only inside the process. A snapshot serializes the map into a
file so that a later process can reconstruct it. The snapshot is a **full copy**,
not a write-ahead log; this keeps the format and recovery logic simple enough to
explain and test.

## 2.2 Atomic replacement

POSIX `rename(2)` atomically changes a directory entry from one name to another
when both names are on the same filesystem. Readers see either the old file or
the new file, never a partially renamed file. The important consequence is that
the temporary file must be created in the **same directory** as the destination.
A rename across filesystems is a copy followed by a delete, which is not atomic.

Windows provides the same guarantee through `MoveFileEx` with
`MOVEFILE_REPLACE_EXISTING`. The C platform layer chooses the correct primitive
at compile time, so the snapshot manager contains no `#ifdef` branches.

Atomic rename protects the directory entry, but it does not, by itself, ensure
that the file contents have reached stable storage. The data must be flushed and
synchronised before the rename. On POSIX, the directory entry also needs an
`fsync` so the rename survives a power loss.

## 2.3 Why `fsync` matters

`write()` normally copies data into the operating system's page cache. A process
crash does not lose that data because the kernel still owns it, but a power loss
can. `fsync(fd)` asks the kernel to transfer the file's data and metadata to the
storage device and wait for completion. Without it, a rename can be durable while
the new file's contents are still only in volatile cache.

The writer therefore performs:

```text
fwrite -> fflush -> fsync/_commit(file) -> rename -> fsync(directory)
```

Windows does not permit opening a directory as a normal file, so the directory
`fsync` step is skipped there. The Windows build uses `_commit` for the file and
`MOVEFILE_WRITE_THROUGH` for the rename. The code documents this platform
difference rather than pretending the guarantee is identical.

## 2.4 Checksums

A checksum detects accidental corruption: a flipped bit, a truncated transfer,
a bad sector, or a file edited by mistake. The project uses SHA-256 over every
byte before the trailer and stores the 32-byte digest at the end. SHA-256 is
overkill for accidental corruption compared with CRC32, but it has a standard
definition, is easy to test against known vectors, and removes any collision
concern at this scale. It is **not** a signature: an attacker who can rewrite the
file can also recompute the checksum. Authentication would require a secret key
or a digital signature and is outside the scope.

## 2.5 Why C?

The assignment requires a C implementation, and C is a good fit for the subject.
The project exposes the actual mechanisms instead of hiding them behind a
runtime: manual memory management, explicit byte layouts, file descriptors,
`fsync`/`_commit`, atomic rename, and platform-specific threads and sockets. The
same source builds on Windows and POSIX because a small platform layer isolates
the non-portable calls. Everything above that layer is plain C99.

# 3. Requirements

## 3.1 Functional requirements

| ID | Requirement |
| --- | --- |
| F1 | Insert or update a string key with a string value |
| F2 | Read one value, list all entries, and delete one key |
| F3 | Reject empty keys, control characters, and keys over 256 UTF-8 bytes |
| F4 | Reject values over 64 KiB |
| F5 | Create a snapshot of a consistent point in time |
| F6 | List available snapshots newest-first |
| F7 | Restore a snapshot only after complete validation |
| F8 | Provide a browser interface for all operations |
| F9 | Provide a REST API and a CLI using the same core |
| F10 | Survive restart by explicitly restoring a snapshot |

## 3.2 Non-functional requirements

| ID | Requirement |
| --- | --- |
| N1 | No third-party runtime dependencies |
| N2 | Thread-safe access from multiple HTTP client threads |
| N3 | A failed write leaves the previous snapshot intact |
| N4 | A failed restore leaves the live store unchanged |
| N5 | Snapshot names cannot escape the snapshot directory |
| N6 | Invalid input produces a clear 4xx error, not a crash |
| N7 | The project builds on Windows and Linux |
| N8 | Every core behaviour is covered by automated tests |
| N9 | The build uses strict C99 with warnings enabled |

# 4. System Architecture

![Architecture of KV Snapshot](images/architecture.svg)

The system has five layers:

| Layer | Files | Responsibility |
| --- | --- | --- |
| Dashboard | `web/` | Display entries and snapshots; call the API; show errors |
| HTTP server | `src/server.c` | Parse requests and JSON; map errors to status codes |
| Store | `src/store.c`, `src/hashmap.c` | Thread-safe hash map and input validation |
| Snapshot engine | `src/snapshot.c`, `src/platform.c` | Binary format, checksum, atomic writer, safe restore |
| Disk | `snapshots/*.kvs` | Immutable snapshot files |

The dashboard never touches files directly. Every operation goes through the
API, and the API calls the same `KvStore` and `KvSnapshotManager` objects used by
the CLI. This gives one implementation of each rule: validation is not
duplicated in JavaScript, and a bug fixed in the store is fixed for every
client.

## 4.1 Read and write flow

A write request follows this path:

```text
browser -> POST /api/entries -> JSON parser -> kvs_store_set()
        -> validate UTF-8 and limits -> lock mutex -> hash-map update -> unlock
        -> JSON response
```

The write is visible to other readers immediately. It is **not** durable until a
snapshot is created. This is an explicit design choice, and it is shown in the
dashboard subtitle and documentation.

A snapshot request follows this path:

```text
POST /api/snapshots -> kvs_snapshot_manager_create()
                    -> kvs_store_snapshot()      (clone under store mutex)
                    -> kvs_snapshot_encode()     (outside store mutex)
                    -> temp file, flush, fsync, rename, fsync directory
                    -> JSON response
```

## 4.2 Concurrency model

The HTTP server accepts connections on a listening socket and creates one worker
thread per connection. Two mutexes protect shared state:

- **Store mutex:** protects the hash map for single operations and for the clone
  used by a snapshot.
- **Snapshot-manager mutex:** serialises snapshot creation and restore so two
  writers cannot race on the same directory or on the live swap.

Disk I/O is never performed while the store mutex is held. A snapshot clones the
map in O(n), releases the store mutex, and then serialises the copy. This keeps
normal reads and writes responsive during snapshot creation.

A single mutex is used instead of a reader–writer lock because the critical
sections are tiny and one mutex is easier to prove correct. The platform layer
maps it to a Win32 `CRITICAL_SECTION` or a POSIX `pthread_mutex_t`.

# 5. Snapshot File Format

![Snapshot file format](images/file-format.svg)

All integers are big-endian. The format is versioned and begins with a magic
number so that a random file is rejected immediately.

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | Magic bytes `KVSN` |
| 4 | 1 | Format version (`1`) |
| 5 | 3 | Reserved padding, zero |
| 8 | 4 | Number of entries |
| 12 | variable | Entries, sorted by key |
| end − 32 | 32 | SHA-256 of all preceding bytes |

Each entry is length-prefixed:

| Size | Field |
| --- | --- |
| 2 | Key length in bytes |
| 4 | Value length in bytes |
| key length | UTF-8 key bytes |
| value length | UTF-8 value bytes |

The checksum covers the header and every entry, but not itself. Sorting keys
before serialisation makes output deterministic, which simplifies testing and
makes two equal stores produce equal files.

## 5.1 Why a binary format?

A JSON file would be easier to inspect, but a binary format makes the important
fields explicit and lets the reader validate lengths before allocating or
copying. It also demonstrates byte-order and bounds-checking work that is hidden
by a serializer. The trade-off is that the file is not human-readable; the
`Format-Hex` demo and this document explain its structure.

## 5.2 Limits and validation

The reader rejects:

- files shorter than the 12-byte header plus the 32-byte checksum
- a checksum mismatch
- wrong magic bytes
- an unsupported version
- more than 100,000 entries
- key lengths of zero or more than 256
- value lengths over 64 KiB
- an entry whose lengths point past the end of the file
- invalid UTF-8
- duplicate keys
- trailing bytes after the last entry

The checksum is verified **before** entry parsing. This means corrupted lengths
are never trusted, even for one iteration. Every length is then checked against
the remaining body size before a pointer is advanced.

# 6. Atomic Write Protocol

![Atomic write protocol](images/atomic-write.svg)

The writer in `kvs_platform_write_atomic()` performs six steps:

1. Encode the map into one contiguous byte buffer.
2. Open `snap-….kvs.tmp` in the same directory and write the bytes with
   `fwrite`.
3. `fflush()` the C stream, then call `fsync()` on POSIX or `_commit()` on
   Windows.
4. Close the file and check for a close error.
5. Rename the temporary file to the final unique name with `rename()` or
   `MoveFileExA`.
6. On POSIX, open the directory and `fsync` it.

If any step fails, the temporary file is removed and a `KVS_ERR_WRITE` error is
returned. The old snapshot is never opened for writing, so it cannot be damaged.

## 6.1 Crash matrix

| Crash point | State on disk | Recovery |
| --- | --- | --- |
| During `fwrite` to temp | All existing snapshots intact; temp may exist | Startup removes stale `.tmp` |
| After file `fsync` | Existing snapshots intact; complete temp | Startup removes temp; existing snapshots still valid |
| During rename | Existing snapshots intact; new name appears complete or not at all | Filesystem atomicity guarantees one complete directory entry |
| After rename, before directory `fsync` (POSIX) | Existing snapshots intact; the new name may or may not survive power loss | Either outcome is a complete file; no partial data |
| During restore | Live store unchanged until the swap | Error returned; old state remains |

A process crash is easier to survive than a power loss because the page cache
survives. The protocol is designed for the harder case and therefore also covers
the easier one.

## 6.2 Concurrent snapshots

`kvs_snapshot_manager_create()` holds the manager mutex for the whole create
operation. Two simultaneous requests are therefore serialised. The alternative
would be to return `409 Conflict`, but serialising is simpler and snapshots are
fast relative to human interaction. Reads and writes continue during the file
write because the store mutex is released before serialisation.

## 6.3 Stale temporary files

A crash can leave a `.tmp` file. `kvs_snapshot_manager_init()` scans the
directory for `*.tmp` and deletes them. A temp file is never a valid snapshot:
the real name is only created by the atomic rename, and restore only accepts
names ending in `.kvs`. The names of cleaned files are recorded so the status API
can report them.

# 7. Safe Restore

![Restore validation flow](images/restore-flow.svg)

Restore is intentionally conservative:

1. Reject a name containing a path separator or not ending in `.kvs`.
2. Resolve the file inside the manager's directory.
3. Check that the path is a regular file, not a directory or device.
4. Read the **entire** file into memory.
5. Verify the SHA-256 checksum.
6. Parse the header, magic, version, and entry count.
7. Bounds-check every length before reading.
8. Decode and validate every key and value.
9. Build a new hash map.
10. Only after all steps succeed, call `kvs_store_replace_all()`.

`kvs_store_replace_all()` validates the complete incoming map before taking the
store mutex, then swaps the map structure under the mutex. If any step before
the swap fails, the live map is untouched.

## 7.1 Restore semantics

Restore is a **rollback**, not a merge. Keys that exist now but not in the
snapshot disappear; keys in the snapshot return. The GUI confirmation text says
this explicitly. Because the whole map is swapped, writes that complete during
validation are discarded; writes that arrive after the swap operate on the
restored state. This is the expected meaning of “replace the live state with this
snapshot.”

# 8. Implementation Walkthrough

## 8.1 The hash map

`src/hashmap.c` implements a chained hash map. Each entry stores the key bytes,
value bytes, their lengths, a cached 64-bit FNV-1a hash, and a `next` pointer.
The table starts at 16 buckets and doubles when the load factor would exceed
75%. Lookup compares the cached hash, the key length, and then the bytes, so a
hash collision cannot produce a false match.

Keys and values are copied into separately allocated buffers. This makes the map
independent of caller buffers and lets a snapshot clone own its memory. The
clone function walks every bucket and inserts copies into a new map; it is used
by the store's snapshot operation.

## 8.2 The store

The store is a `KvMap` plus a `KvsMutex`:

```c
int kvs_store_set(KvStore *store, const char *key, size_t key_length,
                  const char *value, size_t value_length, int *created,
                  KvsError *err)
{
    if (kvs_validate_key(key, key_length, err) != 0 ||
        kvs_validate_value(value, value_length, err) != 0) {
        return -1;
    }

    kvs_mutex_lock(&store->lock);
    result = kvs_map_set(&store->map, key, key_length,
                         value, value_length, created, err);
    kvs_mutex_unlock(&store->lock);
    return result;
}
```

Validation occurs outside the mutex because it uses only the arguments. The
check-and-set happens inside the mutex so the `created` result is accurate even
with concurrent writers. `kvs_store_items_sorted()` copies the entries under the
mutex and sorts the copy after releasing it, so sorting does not block writers.

The key concurrency primitive is the clone:

```c
int kvs_store_snapshot(KvStore *store, KvMap *copy, KvsError *err)
{
    kvs_mutex_lock(&store->lock);
    result = kvs_map_clone(&store->map, copy, err);
    kvs_mutex_unlock(&store->lock);
    return result;
}
```

The copy is consistent because no writer can mutate the map while it is being
built. The mutex is released before encoding or disk I/O.

## 8.3 Encoding and decoding

`kvs_snapshot_encode()` validates every entry, collects pointers to the entries,
sorts them by key bytes, computes the total size with overflow checks, writes the
12-byte header, then each entry header and its UTF-8 bytes. It appends the
SHA-256 of the body.

`kvs_snapshot_decode()` starts by checking the minimum size, splits the last 32
bytes from the body, and compares hashes with a constant-time XOR accumulation.
It then reads the fixed header, checks magic/version/count, and walks the
entries with an explicit offset. Every length is checked against the remaining
body size before any bytes are read. Duplicate keys and trailing bytes are
rejected.

## 8.4 The atomic writer

```c
file = fopen(temporary, "wb");
fwrite(data, 1, length, file);
fflush(file);
fsync_file(file);          /* fsync or _commit */
fclose(file);

rename(temporary, path);   /* MoveFileEx on Windows */
kvs_platform_fsync_dir(directory, err);
```

The destination path is never opened with `"w"`, which is the critical
difference from a naïve implementation. The cleanup path closes the stream,
removes the temporary file, and returns a project error. The temp name is
derived from the final name, so it is always in the same directory.

## 8.5 Snapshot manager

The manager owns the directory, a mutex, and the list of cleaned temp files.
`create()` takes the manager mutex, clones the store, generates a UTC timestamp
name, writes the file, and returns metadata. `restore()` resolves and validates
the name, reads and parses the complete file, then swaps the state. `list()` reads
only the 12-byte header for the dashboard; the full checksum is deferred until
restore.

File names are generated as
`snap-YYYYMMDD-HHMMSS-microseconds.kvs`, with a numeric suffix if a collision
occurs. UTC is used so names sort naturally and are unambiguous across machines.
The list order is descending timestamp, then descending collision counter, so
`-10` is correctly newer than `-2`.

## 8.6 HTTP API

`src/server.c` implements a small HTTP/1.1 server directly on sockets. It parses
the request line and headers, enforces a 16 KiB header limit and a 2 MiB body
limit, reads exactly `Content-Length` bytes, and routes the request through
explicit `if` statements. Each connection runs on its own thread.

The error boundary maps project error codes to HTTP responses:

| Error | HTTP response |
| --- | --- |
| `KVS_ERR_VALIDATION` | 400 `validation_error` |
| `KVS_ERR_NOT_FOUND` | 404 `not_found` |
| `KVS_ERR_CORRUPT` | 422 `snapshot_corrupt` |
| `KVS_ERR_WRITE` | 500 `snapshot_write_error` |
| `KVS_ERR_IO` | 500 `snapshot_error` |
| unexpected error | 500 `internal_error` (details on the server console) |

Every response has `Content-Length`, a content type, and a JSON body. Static
dashboard files are served from a fixed allow-list, so a request cannot ask the
server to read an arbitrary project file. A Content-Security-Policy restricts the
page to its own scripts and styles. There is no CORS configuration because the
dashboard is same-origin and the server binds to localhost by default.

## 8.7 Browser dashboard

The dashboard is plain HTML, CSS, and JavaScript. It loads `/api/status`,
`/api/entries`, and `/api/snapshots` in parallel, renders the table with DOM
APIs, and uses `textContent` for every user value. Avoiding `innerHTML` for user
data prevents stored XSS.

The interface makes the durability model visible: the subtitle says changes are
in memory, the snapshot card shows file names and sizes, and the activity panel
records session actions. Restore and delete actions require confirmation.

## 8.8 CLI

`src/cli.c` parses a line into tokens, supports single and double quotes, and
calls the same store and manager as the server. It is useful when a projector,
browser, or HTTP port is unavailable, and it proves the core is independent of
the web layer.

## 8.9 Platform layer

`src/platform.c` is the only file with substantial conditional compilation. It
provides:

- threads and mutexes (`CreateThread`/`CRITICAL_SECTION` or pthreads)
- socket initialisation, bind, listen, accept, read, write, and close
- file size, modification time, read, remove, and directory creation
- atomic write with the correct Windows or POSIX rename
- UTC time formatting with microsecond precision
- browser launch and Ctrl+C handling

Keeping these details in one file means the snapshot and store code is portable
C99 with no platform branches. The cost is a larger platform file, which is
documented in the viva guide.

# 9. API Design

The complete contract is in `docs/API.md`. The main endpoints are:

| Method | Path | Result |
| --- | --- | --- |
| GET | `/api/health` | liveness |
| GET | `/api/status` | counts, data directory, latest snapshot |
| GET | `/api/entries` | list entries |
| GET | `/api/entries/{key}` | one value |
| POST | `/api/entries` | create/update |
| DELETE | `/api/entries/{key}` | delete |
| GET | `/api/snapshots` | list files |
| POST | `/api/snapshots` | create snapshot |
| POST | `/api/restore` | restore by file name |

Example:

```bash
curl -X POST http://127.0.0.1:8080/api/entries \
  -H "Content-Type: application/json" \
  -d '{"key":"owner","value":"Seif"}'
```

All successful responses include `"ok": true`. All failures include a stable
`error.code` and a human-readable message. Validation is performed in the store,
not only in the GUI, so a direct API call cannot bypass the limits.

# 10. Testing and Evaluation

## 10.1 Strategy

The tests are organised by the layer they exercise, plus a dedicated
failure-injection file. The goal is not only to show that the happy path works,
but to prove that the safety claims hold when the operating system returns
errors. The harness counts every assertion and exits non-zero on the first
failure in a scenario.

| Test file | Test functions | Focus |
| --- | ---: | --- |
| `tests/test_store.c` | 13 | validation, CRUD, Unicode, copies, concurrent access |
| `tests/test_snapshot.c` | 27 | binary format, malformed files, manager, path safety |
| `tests/test_failure.c` | 9 | write/fsync/rename/read failures, corruption, concurrency |
| `tests/test_json.c` | 11 | parsing, escapes, Unicode, invalid input |
| `tests/test_api.c` | 18 | HTTP CRUD, errors, snapshots, static dashboard |
| **Total** | **78** | **1,114 assertions** |

Run with:

```bat
mingw32-make test
```

On POSIX:

```bash
make test
```

## 10.2 Failure injection

The platform layer checks four environment variables at the exact I/O boundary:

- `KVS_FAIL_WRITE` simulates a failed write after the temp file is opened.
- `KVS_FAIL_FSYNC` simulates a failed `fsync`/`_commit`.
- `KVS_FAIL_RENAME` simulates a failed atomic rename.
- `KVS_FAIL_READ` simulates a failed snapshot read.

The failure tests also flip a snapshot byte to break the checksum, truncate a
snapshot, leave a stale `.tmp` file before manager startup, run four threads
creating snapshots concurrently, and mutate the store from a writer thread while
a snapshot is being created.

The assertions check not only that an error was returned, but that the previous
snapshot bytes are unchanged, the live store is unchanged, the temporary file is
gone, and all concurrent snapshots are valid.

## 10.3 Manual verification

The dashboard was exercised in a real browser: create, edit, delete, snapshot,
restore, corrupt-file restore, search, and keyboard shortcuts. The CLI was
exercised with quoted values, snapshot creation, listing, and restore. A server
restart with `--load-latest` was also verified. A smoke test on port 8090
confirmed health, status, CRUD, Unicode round-trips, snapshot creation, restore,
404 handling, and static dashboard assets.

## 10.4 Results

- All 78 test functions pass on Windows with MinGW gcc 6.3.0.
- The suite reports **1,114 assertions, 0 failures**.
- The build uses `-std=c99 -Wall -Wextra -pedantic` and produces no warnings.
- CI runs the same build and test commands on Ubuntu and Windows.
- No third-party C libraries are required.
- The dashboard loads with no JavaScript console errors.
- Corrupt snapshots produce a clear 422 response and leave live data intact.

## 10.5 What the tests do not prove

The tests inject errors at the C I/O boundary; they do not physically cut power
to a disk. True power-loss testing requires fault-injecting filesystems or
hardware. The protocol follows the POSIX ordering rules, but an empirical power
test is outside the scope of a course project. This limitation is stated
explicitly rather than hidden.

# 11. Edge Cases

| Scenario | Handling |
| --- | --- |
| Disk full during snapshot | Temp file removed; old snapshot and live store intact; 500 error |
| Crash mid-write | Startup deletes stale `.tmp`; old snapshot remains valid |
| Checksum mismatch | Restore rejected with 422 before parsing; live state unchanged |
| Truncated/wrong format | Bounds and header checks reject the file; no partial parse |
| Missing snapshot | 404 with a clear message; no crash |
| Invalid GUI input | GUI checks; store/API re-check and return 400 |
| Concurrent snapshot and write | Clone under mutex; consistent point-in-time file |
| Permission denied | OS error wrapped as a write error; 500 response |
| Two snapshots at once | Manager mutex serialises; both files valid |
| Path traversal in filename | Separator, drive-colon, and suffix checks reject it; 400 |
| Stale temp file | Removed on manager startup and reported |
| Oversized value | Rejected at 64 KiB with 400 |
| Unicode | UTF-8 round-trip tested with Arabic and emoji |
| Windows directory `fsync` | Skipped with documented weaker guarantee |

# 12. Limitations and Future Work

- **Single process:** there is no replication or shared storage between
  processes.
- **No automatic snapshot policy:** the user chooses when to snapshot. A future
  version could snapshot every N writes or on shutdown.
- **No retention policy:** old snapshots accumulate. A future version could keep
  the newest N and delete older files safely.
- **Full-file snapshots:** each snapshot copies the whole store. For a much
  larger store, an append-only log plus compaction would be more efficient.
- **No encryption or signatures:** the checksum detects corruption, not
  malicious modification.
- **Windows durability:** directory `fsync` is not available, so the rename's
  power-loss guarantee is weaker than on POSIX.
- **No authentication:** the server is local-only by default.
- **Fixed request limit:** bodies over 2 MiB are rejected; this is intentional
  for a local demo.

# 13. Team Roles

The team followed a layered split so that each person could own a file or a
vertical slice without blocking others. The full table is in `docs/TEAM.md`;
final names and percentages are filled in through `docs/team.json` before
submission.

| Role | Responsibility |
| --- | --- |
| Team Lead / Integrator | Architecture, interfaces, integration, reviews |
| Store Developer | Hash map, validation, mutex protection |
| Snapshot Writer | Encoding, temp file, `fsync`, rename |
| Restore & Validation | Checksums, parsing, safe swap |
| API Developer | HTTP parser, routes, JSON, status codes |
| GUI Developer 1 | Table, add/edit/delete |
| GUI Developer 2 | Snapshot controls, errors, responsive layout |
| QA Lead | Test plan, failure injection, acceptance |
| QA / Tester | Unit/integration tests, CI, clean build |
| Documentation Lead | Report, README, diagrams, demo |

### 13.1 Team members

> Names and contribution percentages are maintained in `docs/team.json`.

<!-- TEAM_TABLE -->

# 14. Conclusion

KV Snapshot demonstrates that durability is an ordering problem, not just a
file-writing problem. The project combines a simple in-memory data structure
with a carefully ordered snapshot protocol: a consistent copy, a same-directory
temp file, `fsync`, atomic rename, and directory `fsync`. Restore reverses the
process with full validation before any live state changes. The result is a
small system whose normal path is easy to explain and whose failure paths are
explicitly tested.

The C implementation deliberately avoids third-party libraries so that every
layer—hash map, store, format, writer, restore, HTTP server, and GUI—can be
inspected and defended. The 78 test functions, including injected disk and
rename failures, show that the safety claims are not only comments in the code.

# Appendix A: Running the Project

```bat
REM Build
mingw32-make

REM Dashboard with sample data
kv-snapshot.exe serve --demo --open

REM Normal start
kv-snapshot.exe serve

REM Restore newest snapshot on startup
kv-snapshot.exe serve --load-latest

REM CLI
kv-snapshot.exe cli

REM Tests
mingw32-make test
```

On Linux/macOS, use `make`, `./kv-snapshot`, and `make test`. Requirements: a C99
compiler and `make`. No `pip install` step and no third-party C library.

# Appendix B: Short Viva Answers

| Question | Short answer |
| --- | --- |
| Why copy before snapshot? | To get a consistent point in time without holding the store mutex during disk I/O |
| Why not write directly to the snapshot? | A crash would truncate the only valid copy; temp + rename preserves the old file |
| Why same directory? | `rename` is atomic only within one filesystem |
| Why `fsync` the file? | To move data from the page cache to stable storage before rename |
| Why `fsync` the directory? | To make the rename itself durable on POSIX |
| Why checksum before parsing? | Never trust corrupted length fields; reject early |
| Why build a new map on restore? | To avoid partial mutation of live state if parsing fails |
| Why a mutex if only one process? | The HTTP server has one thread per connection; compound operations still need mutual exclusion |
| Why not SQLite? | The project is about implementing the snapshot protocol, not using a database |
| What happens on disk full? | Temp is removed, old snapshot and live store remain, API returns 500 |
| What happens on bad checksum? | 422, live store untouched |
| Is the checksum encryption? | No, it detects accidental corruption only |
| Why C? | The assignment requires it, and it exposes the OS primitives the project is studying |

A longer guide with 30 questions and live-modification exercises is in
`docs/CODE_GUIDE.md`.

# Appendix C: File Map

| Path | Purpose |
| --- | --- |
| `src/main.c` | Command parsing and server startup |
| `src/store.c/.h` | Validation, locking, sorted views, whole-state swap |
| `src/hashmap.c/.h` | Chained hash map with FNV-1a hashing |
| `src/snapshot.c/.h` | Format, checksum, atomic writer, manager, restore |
| `src/server.c/.h` | HTTP/1.1 server, REST routes, static dashboard |
| `src/json.c/.h` | Bounded JSON parser and string escaping |
| `src/cli.c/.h` | Interactive terminal client |
| `src/platform.c/.h` | Threads, sockets, files, time, signals |
| `src/sha256.c/.h` | SHA-256 implementation |
| `src/utf8.c/.h` | UTF-8 validation and decoding |
| `src/buffer.c/.h` | Growable byte/string buffer |
| `src/util.c/.h` | String, path, and time helpers |
| `src/error.c/.h` | Project error codes and messages |
| `web/index.html` | Dashboard layout |
| `web/style.css` | Dashboard design and responsive rules |
| `web/app.js` | API calls, rendering, dialogs, activity log |
| `tests/` | 78 test functions, 1,114 assertions |
| `docs/` | Report, API contract, demo script, code guide, slides |
| `tools/build_docs.py` | Regenerates PDFs and slides from Markdown/JSON |
| `.github/workflows/ci.yml` | CI on Ubuntu and Windows |

# References

1. A. Silberschatz, P. B. Galvin, and G. Gagne, *Operating System Concepts*,
   10th ed., Wiley, 2018.
2. ISO/IEC 9899:1999, *Programming languages — C*.
3. Linux man-pages project, `fsync(2)`, `rename(2)`, and `open(2)`.
4. Microsoft Learn, `MoveFileExA`, `_commit`, `CreateThread`, and
   `CRITICAL_SECTION` documentation.
5. LWN.net, “Ensuring data reaches disk,” <https://lwn.net/Articles/457667/>.
6. NIST, “Secure Hash Standard (SHS),” FIPS PUB 180-4, 2015.
7. SQLite, “Atomic Commit In SQLite,” <https://www.sqlite.org/atomiccommit.html>.
