# KV Snapshot — Complete Project Guide

**Purpose:** everything you need to run the project, understand it end to end, and defend it in the discussion.
**Project:** KV Snapshot — a crash-safe key–value store in C99
**Institution:** Egyptian Chinese University (ECU)
**Version:** 2.0.0

---

## How to use this guide

This file is written in the order you should learn the project:

1. **Run it first** (Section 2). Seeing the dashboard makes the rest concrete.
2. **Read the story** (Sections 1 and 4–8). These explain what problem the project solves and how the pieces fit.
3. **Open the code** (Section 9) and follow the reading order with the source beside you.
4. **Rehearse** (Sections 3, 13, 14). The demo script and questions are for the discussion day.

The companion documents go deeper in specific areas:

| Document | Use it for |
| --- | --- |
| `docs/CODE_GUIDE.md` | 30 likely questions, file-by-file deep dive, live modifications |
| `docs/REPORT.md` | Formal report: requirements, design, evaluation |
| `docs/API.md` | Exact REST contract and status codes |
| `docs/DEMO.md` | Short demo checklist |
| `docs/KV-Snapshot-Project-Guide.pdf` | This guide as a printable PDF |

---

## 1. The project in one page

### 1.1 The problem

A normal in-memory key–value store is fast but forgets everything when the
process exits or the machine loses power. The naive fix — write the whole store
to a file on every change — creates two new problems:

- the program becomes slow because every write waits for the disk;
- a crash in the middle of writing leaves a **half-written file** that looks
  like a valid snapshot but is not.

The project treats those as separate concerns. Reads and writes stay in memory.
Durability is an explicit operation: **create a snapshot**.

### 1.2 The central idea

> Keep the live data in a hash map. When the user asks for a snapshot, copy the
> map, encode the copy into a checksummed binary file, write it to a temporary
> file, flush and synchronise it, then rename it into place atomically. When
> restoring, verify the entire file before replacing the live map.

That sentence contains the whole architecture: a fast path in memory and a
careful path on disk.

### 1.3 What the project promises

| Promise | How it is achieved |
| --- | --- |
| Reads and writes do not wait for disk I/O | The live map is in memory; snapshots copy it and write outside the store lock |
| A snapshot is a consistent point in time | The map is cloned under the store mutex before encoding |
| A crash never publishes a half-written file | Data goes to `name.kvs.tmp`, then an atomic rename publishes `name.kvs` |
| A corrupt file never reaches live memory | SHA-256, magic, version, lengths, UTF-8, duplicates, and trailing bytes are all checked first |
| A failed restore changes nothing | Decoding builds a **new** map; the live map is replaced only at the final swap |
| Two snapshots do not interleave | A manager mutex serialises create and restore operations |

### 1.4 What it is not

- Not a database server: it is a single-process, localhost demo.
- Not a write-ahead log: every snapshot is a full copy.
- Not secure: there is no authentication or TLS; it binds to `127.0.0.1` by default.
- Not tamper-proof: SHA-256 detects accidental corruption, not a malicious edit.
- Not a multi-process system: two processes sharing one snapshot directory are
  not coordinated.

### 1.5 Numbers to remember

| Item | Value |
| --- | --- |
| Language | C99, no third-party runtime libraries |
| Source modules | 13 `.c` files plus headers in `src/` |
| Test functions | 78 |
| Assertions | 1,114 |
| Snapshot format | `KVSN` version 1, big-endian, SHA-256 trailer |
| Key limit | 1–256 UTF-8 bytes |
| Value limit | 64 KiB |
| Entry limit per snapshot | 100,000 |
| CI | Windows and Ubuntu, both green |

---

## 2. Run it on Windows

All commands below are **PowerShell**, starting in the project folder.

### 2.1 Check the tools

```powershell
cd "D:\programming\projects\system programming\kv-snapshot"
gcc --version
mingw32-make --version
```

You should see a MinGW `gcc` version and a GNU make version. If either command
is not found, open a new terminal first; the MinGW `bin` folder must be on
`PATH`.

### 2.2 Build

```powershell
mingw32-make
```

The last line compiles `kv-snapshot.exe`. A successful build prints no errors
and no warnings. If you want to start from a clean state:

```powershell
mingw32-make clean
mingw32-make
```

### 2.3 Start the dashboard

```powershell
.\kv-snapshot.exe serve --demo --open --port 8090
```

Why port `8090`? The default is `8080`, but on this machine port 8080 is already
used by another service. `8090` avoids the conflict.

| Flag | Meaning |
| --- | --- |
| `serve` | Run the REST API and dashboard |
| `--demo` | Add six sample entries when they are absent |
| `--open` | Open the dashboard in the default browser |
| `--port 8090` | Listen on port 8090 instead of 8080 |
| `--data-dir snapshots` | Folder for `.kvs` files (the default) |
| `--load-latest` | Restore the newest snapshot at startup |

Expected banner (the entry count can differ if you already have snapshots):

```
==============================================================
 KV Snapshot 2.0.0
 Entries: 6   Snapshots: 0
 Data directory: snapshots
 Dashboard: http://127.0.0.1:8090/
 Press Ctrl+C to stop.
==============================================================
```

If the browser does not open automatically, visit
**http://127.0.0.1:8090/** manually.

### 2.4 What to do in the dashboard

1. Look at **The store**: six demo entries are listed.
2. Click **New entry**, add `demo_owner` with any value, and save.
3. Edit that entry. The change is visible immediately but is **not on disk yet**.
4. Click **Create snapshot** under **Saved copies**.
5. A new `snap-YYYYMMDD-HHMMSS-microseconds.kvs` file appears.
6. Edit the entry again, then choose **Restore** on the snapshot. The later edit
   disappears: restore is a rollback, not a merge.
7. Open **Session notes** and the storage strip to see the data directory, entry
   count, snapshot count, and the four steps of an atomic save.

### 2.5 Run the CLI

Open a **second** PowerShell window in the same folder. The CLI has its own
in-memory store, so start it from the latest snapshot if you want to see the
server's data:

```powershell
.\kv-snapshot.exe cli --data-dir snapshots --load-latest
```

```
kv> list
kv> set greeting "hello from the CLI"
created
kv> get greeting
hello from the CLI
kv> snapshot
created snap-20261207-171500-123456.kvs (1 entries, 76 bytes)
kv> snapshots
kv> restore snap-20261207-171500-123456.kvs
restored 1 entries from snap-20261207-171500-123456.kvs
kv> quit
```

| Command | Purpose |
| --- | --- |
| `set <key> <value>` | Insert or update; quote values containing spaces |
| `get <key>` | Print one value |
| `del <key>` | Delete an entry |
| `list` | Show every entry |
| `snapshot` | Create a snapshot |
| `snapshots` | List snapshot files |
| `restore <file>` | Validate and restore a snapshot |
| `status` | Show counts and paths |
| `help` | Show the command list |
| `quit` / `exit` | Leave the CLI |

Important: the server and the CLI are separate processes. They share the
`snapshots` folder, not their in-memory maps. A snapshot made in one can be
restored in the other.

### 2.6 Run the tests

```powershell
mingw32-make test
```

Expected final line:

```
1114 checks, 0 failure(s)
```

The suite includes 78 test functions: store, snapshot, JSON, failure injection,
and API tests.

### 2.7 Stop and clean up

- Press **Ctrl+C** in the server window to stop it.
- Delete generated data if you want a fresh start:

```powershell
Remove-Item -Recurse -Force snapshots -ErrorAction SilentlyContinue
mingw32-make clean
```

### 2.8 Troubleshooting

| Symptom | Likely cause | Fix |
| --- | --- | --- |
| `mingw32-make` is not recognized | MinGW is not on `PATH` | Open a new terminal; check `where.exe mingw32-make`; add `C:\MinGW\bin` if needed |
| `gcc` is not recognized | Same | Same |
| `bind failed` or error 10048 | Port already in use | Use `--port 8091` or another free port |
| Dashboard loads without styles | Wrong working directory | Run from the project root; the default `--web-root web` must exist |
| Browser does not open | `--open` unsupported or blocked | Open the printed URL manually |
| Snapshot returns 500 | Folder permission, disk full, antivirus lock | Check `snapshots\`, free space, and retry |
| Restore returns 422 | File is corrupt or was edited | Expected protection; restore an intact snapshot |
| Entries disappear after restart | Memory is not durable by design | Restore a snapshot, or start with `--load-latest` |
| CLI looks empty | It is a separate in-memory process | Start it with `--load-latest` |
| Page says "No snapshots" | No snapshot has been created yet | Click **Create snapshot** |

### 2.9 Linux and macOS

```bash
cd kv-snapshot
make
make test
./kv-snapshot serve --demo --open --port 8090
```

The commands are the same; only the executable name loses `.exe` and the
Makefile uses pthreads instead of Win32 threads.

---

## 3. Five-minute demo for discussion day

Rehearse this once with a timer. The goal is to show **ordering**, not to click
quickly.

| Time | Action | What to say |
| ---: | --- | --- |
| 0:00 | Show the build and the green test line | "The project builds with no third-party libraries and the full suite passes." |
| 0:40 | Start `serve --demo --open --port 8090` | "The live data is in memory; the dashboard talks to a small HTTP server." |
| 1:10 | Point at the store, saved copies, and the four atomic steps | "Durability is an explicit operation, not a side effect of every write." |
| 1:40 | Add and edit an entry | "This is fast because no disk I/O happens under the store lock." |
| 2:20 | Create a snapshot | "The map is cloned, encoded, checksummed, written to a temp file, synchronised, and renamed." |
| 3:10 | Show the `.kvs` file and its first bytes | "`4B 56 53 4E` is `KVSN`; the last 32 bytes are SHA-256." |
| 3:40 | Edit the entry, then restore the snapshot | "Restore is a rollback. The later edit is discarded on purpose." |
| 4:20 | Call `/api/status` | "The same core is exposed through a documented REST API." |
| 4:40 | Close with the guarantee | "A crash leaves the old snapshot or the new one, never a half-written final file." |

### Optional corruption demonstration

Do this only on a snapshot you have backed up.

```powershell
$f = Get-ChildItem snapshots\*.kvs | Sort-Object LastWriteTime | Select-Object -Last 1
Copy-Item $f.FullName "$env:TEMP\kv-backup.kvs" -Force
$bytes = [IO.File]::ReadAllBytes($f.FullName)
$bytes[20] = $bytes[20] -bxor 0xFF
[IO.File]::WriteAllBytes($f.FullName, $bytes)
```

Try **Restore** in the dashboard: the API returns `422 snapshot_corrupt` and the
live entries are unchanged. Then put the backup back:

```powershell
Copy-Item "$env:TEMP\kv-backup.kvs" $f.FullName -Force
```

### Show the API from PowerShell

```powershell
Invoke-RestMethod http://127.0.0.1:8090/api/health
Invoke-RestMethod http://127.0.0.1:8090/api/status | ConvertTo-Json -Depth 4
Invoke-RestMethod -Method Post -Uri http://127.0.0.1:8090/api/entries `
  -ContentType "application/json" -Body '{"key":"discussion","value":"ready"}'
```

PowerShell's `curl` is an alias for `Invoke-WebRequest`. If you want the real
curl examples, use `curl.exe` and the commands in `docs/API.md`.

---

## 4. Architecture at a glance

```
┌───────────────────────────────────────────────────────────────┐
│  Interfaces                                                   │
│  browser dashboard  ·  REST API  ·  interactive CLI           │
└───────────────┬───────────────────────────────┬───────────────┘
                │ HTTP + JSON                   │ direct calls
┌───────────────▼───────────────┐   ┌───────────▼───────────────┐
│  server.c  +  json.c          │   │  cli.c                    │
│  request parsing, routes,     │   │  command loop, same core  │
│  static dashboard files       │   │                           │
└───────────────┬───────────────┘   └───────────┬───────────────┘
                │                               │
                └───────────────┬───────────────┘
                                ▼
                 ┌──────────────────────────────┐
                 │  store.c  +  hashmap.c       │
                 │  validation, mutex, KvMap    │
                 └──────────────┬───────────────┘
                                │ copy / replace
                 ┌──────────────▼───────────────┐
                 │  snapshot.c                  │
                 │  encode, decode, manager     │
                 └──────────────┬───────────────┘
                                │ files, fsync, rename
                 ┌──────────────▼───────────────┐
                 │  platform.c                  │
                 │  Win32 / POSIX layer         │
                 └──────────────────────────────┘
```

The arrows show dependencies, not data flow. `store.c` knows nothing about HTTP;
`snapshot.c` knows how to turn a map into bytes; `platform.c` is the only file
that contains operating-system calls.

### 4.1 Modules in one sentence each

| Module | Responsibility |
| --- | --- |
| `hashmap.c` | Chained hash map: FNV-1a hashing, lookup, insert, delete, clone, resize |
| `store.c` | Thread-safe wrapper: validation, mutex, sorted views, replace-all |
| `snapshot.c` | KVSN encoding/decoding, file names, manager, atomic create/restore |
| `platform.c` | Threads, mutexes, sockets, files, time, directories, signals |
| `server.c` | HTTP/1.1 parsing, REST routes, static dashboard serving |
| `json.c` | Bounded JSON object parser and string escaping |
| `cli.c` | Interactive terminal using the same store and manager |
| `sha256.c` | SHA-256 implementation |
| `utf8.c` | Strict UTF-8 validation and decoding |
| `buffer.c` | Growable byte buffer used for JSON and HTTP output |
| `util.c` | String, number, and path helpers |
| `error.c` | Error codes and human-readable messages |
| `main.c` | Command-line parsing and process lifecycle |

### 4.2 Locks and threads

| Resource | Lock | Held during |
| --- | --- | --- |
| Live map | `KvStore.lock` | Every get/set/delete/copy/replace, never during disk I/O |
| Snapshot directory | `KvSnapshotManager.lock` | Entire create or restore, including file I/O |
| Connection counter | `KvsServer.connection_lock` | Short increments and decrements |
| Console logging | `KvsServer.log_lock` | One log line |

The server accepts connections on the main thread and creates one thread per
connection. Each connection is closed after one request (`Connection: close`),
which keeps the HTTP implementation small and easy to defend.

Lock order is always **manager lock → store lock**, never the reverse. That is
why create and restore cannot deadlock with normal reads and writes.

---

## 5. Follow one request: `POST /api/entries`

This is the path you should be able to narrate without notes.

1. **Accept.** `kvs_server_serve` accepts a socket and allocates a `Connection`.
2. **Read.** The connection thread reads the request line and headers (maximum
   16 KiB), then the body (maximum 2 MiB).
3. **Parse the request line.** `handle_request` looks at the method and path.
4. **Route.** `handle_post` matches `/api/entries`.
5. **Parse JSON.** `read_json_body` calls `kvs_json_parse_object`. The parser
   rejects malformed JSON and enforces the body limit.
6. **Check fields.** The route requires both `key` and `value`, and both must be
   JSON strings (`is_string`).
7. **Validate and store.** `kvs_store_set` checks the key rules, the value
   limit, and the entry count, then locks the map and inserts or updates.
8. **Respond.** A new key returns `201 Created`; an update returns `200 OK`.
   The response is JSON with `"ok": true`, `"created"`, `"key"`, and `"value"`.
   The JSON writer escapes the strings, so quotes and control characters cannot
   break the response.

Two details worth saying out loud:

- The store lock is held only around the map operation. No `fwrite`, `fsync`, or
  network call happens under it.
- The dashboard renders values with `textContent`, not `innerHTML`, so stored
  text cannot inject HTML into the page.

### 5.1 Validation rules

| Field | Rule |
| --- | --- |
| Key | 1–256 UTF-8 bytes; not all whitespace; no control characters (code points below 32 or 127) |
| Value | 0–65,536 UTF-8 bytes |
| Entries | At most 100,000 in one snapshot |
| Request body | At most 2 MiB |
| Snapshot name | Plain `.kvs` file name; no `/`, `\`, `:`, `.` or `..` |

Validation is enforced twice: when data enters through the API or CLI, and again
when a snapshot is decoded. The second check matters because a file on disk is
untrusted input.

---

## 6. Follow one snapshot: memory to durable file

### 6.1 The steps

1. **Serialise snapshot operations.** `kvs_snapshot_manager_create` takes the
   manager mutex.
2. **Copy the map.** `kvs_store_snapshot` takes the store mutex, clones every
   entry into a private `KvMap`, and releases the store mutex. Normal traffic
   continues while the copy is encoded and written.
3. **Sort the keys.** Encoding sorts entries by key so the same data produces
   the same bytes. Deterministic output makes comparison and debugging easier.
4. **Encode.** `kvs_snapshot_encode` writes the 12-byte header, each entry, and
   the SHA-256 trailer into one buffer.
5. **Choose a unique name.** The name contains the UTC timestamp to the
   microsecond. If that name already exists, `-2`, `-3`, and so on are appended.
6. **Write a temporary file.** `kvs_platform_write_atomic` opens
   `snap-….kvs.tmp` in the **same directory** as the final file.
7. **Flush the C stream.** `fflush` pushes buffered bytes into the operating
   system.
8. **Synchronise the file.** `fsync` on POSIX or `_commit` on Windows asks the
   operating system to persist the data.
9. **Close and check.** `fclose` is checked; a close error is still a write
   error.
10. **Publish atomically.** `rename` on POSIX or
    `MoveFileExA(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)` on
    Windows replaces the directory entry in one step.
11. **Synchronise the directory (POSIX).** The rename itself is metadata; the
    directory `fsync` makes that metadata durable.
12. **Return the information.** The manager reads the file size and modification
    time and fills `KvSnapshotInfo`.

### 6.2 Why every step exists

| Step | If you skipped it |
| --- | --- |
| Copy before I/O | The store mutex would be held for the whole disk write, blocking every read and write |
| Write to a temp file | A crash could leave a partial file at the final name |
| `fflush` | Data could remain in the C library buffer and never reach the OS |
| `fsync` / `_commit` | The rename could be durable while the file contents are not |
| Atomic rename | Readers could observe a file that is still being written |
| Directory `fsync` | The new name could disappear after a power loss on POSIX |

### 6.3 Crash matrix

| Crash point | Final `.kvs` | Temp file | Live memory | Next startup |
| --- | --- | --- | --- | --- |
| During copy or encode | Unchanged | None | Intact | Old snapshots usable |
| During `fwrite` / `fflush` | Unchanged | Partial | Intact | Stale `.tmp` removed |
| During `fsync` / `_commit` | Unchanged | Complete or partial | Intact | Stale `.tmp` removed |
| After `fsync`, before rename | Unchanged | Complete | Intact | Snapshot is lost, old data safe |
| During rename | Either old or new | May exist | Intact | Atomic publish |
| After rename, before directory `fsync` | New file visible | None | Intact | On POSIX a power loss may lose the name |
| After directory `fsync` | New file durable | None | Intact | Fully durable |

The important sentence for the doctor:

> A crash can lose the newest snapshot, but it cannot publish a half-written
> final file, and it cannot corrupt the live store.

### 6.4 The failure hooks

The tests simulate disk failures with environment variables:

| Variable | Simulated failure |
| --- | --- |
| `KVS_FAIL_WRITE` | Failure while writing the temp file |
| `KVS_FAIL_FSYNC` | Failure at the file synchronisation step |
| `KVS_FAIL_RENAME` | Failure at the atomic publish step |
| `KVS_FAIL_READ` | Failure while reading a snapshot back |

Each hook takes the same cleanup path as a real failure: the temp file is
removed where appropriate, an error is returned, and the live store is left
untouched.

---

## 7. Follow one restore: file to live memory

Restore is deliberately paranoid. A snapshot file is untrusted input, even if
the program wrote it earlier.

1. **Validate the name.** `snapshot_name_valid` rejects empty names, names
   without `.kvs`, separators (`/`, `\`), a colon on Windows, and `.` / `..`.
2. **Resolve the path.** The manager joins the data directory and the file name.
   The caller never supplies a path.
3. **Check that it exists.** `kvs_platform_is_regular_file` rejects directories
   and special files.
4. **Read the whole file.** `kvs_platform_read_file` reads it into memory.
5. **Verify the checksum first.** SHA-256 is computed over everything except the
   last 32 bytes and compared with the trailer.
6. **Check the header.** Magic must be `KVSN`, version must be `1`, and the entry
   count must not exceed 100,000.
7. **Validate every entry.** For each entry:
   - the 6-byte entry header must fit;
   - the key length must be 1–256;
   - the value length must be at most 64 KiB;
   - key plus value must fit inside the remaining body;
   - key and value must be valid UTF-8;
   - the key rules must pass (no control characters, not all whitespace);
   - the key must not already exist in the new map.
8. **Check the end.** After the last entry, the offset must equal the body
   length. Trailing bytes are an error.
9. **Swap.** Only after every check succeeds does
   `kvs_store_replace_all` take the store mutex and replace the live map with
   the decoded one.
10. **Free the old map.** The previous live data is released after the swap.

If any step fails, the new map is freed and the live map is untouched. That is
why the project says restore is **all-or-nothing**.

Restore is a **replacement**, not a merge. If the snapshot contains keys A and
B, and live memory currently has A and C, the result is exactly A and B. C is
gone. This is rollback semantics.

---

## 8. The KVSN file format

### 8.1 Layout

All integers are **big-endian**.

| Offset | Size | Field |
| ---: | ---: | --- |
| 0 | 4 | Magic: `K V S N` (`4B 56 53 4E`) |
| 4 | 1 | Format version: `1` |
| 5 | 3 | Reserved, written as zero |
| 8 | 4 | Number of entries |
| 12 | … | Entries, sorted by key |
| end − 32 | 32 | SHA-256 of every preceding byte |

Each entry:

| Size | Field |
| ---: | --- |
| 2 | Key length in bytes |
| 4 | Value length in bytes |
| key length | UTF-8 key |
| value length | UTF-8 value |

### 8.2 A 76-byte example

Key `greeting` (8 bytes), value `hello from the CLI` (18 bytes):

```
12-byte header
+ 2-byte key length
+ 4-byte value length
+ 8-byte key
+ 18-byte value
+ 32-byte SHA-256
= 76 bytes
```

The first bytes of the file are:

```
4B 56 53 4E 01 00 00 00 00 00 00 01
K  V  S  N  v1  reserved   count = 1
```

### 8.3 Why this format

- **Binary** keeps the file compact and the parsing predictable.
- **Big-endian** is the conventional network byte order and is explicit in the
  code (`read_u16_be`, `read_u32_be`, `write_u16_be`, `write_u32_be`).
- **Sorted keys** make the output deterministic.
- **SHA-256 trailer** catches truncation and accidental corruption.
- **A version byte** leaves room for a future format without guessing.

The checksum covers the header and every entry. It does not cover the trailer
itself, for obvious reasons. It is an integrity check, not a signature: someone
who can rewrite the file can also recompute the hash.

---

## 9. Code map and reading order

Do not read the files alphabetically. Read them in the order data flows.

### 9.1 The short reading order

1. `src/hashmap.c` — what the data is.
2. `src/store.c` — validation and the mutex boundary.
3. `src/snapshot.c` — map to bytes, bytes to map, manager.
4. `src/platform.c` — the real file and thread calls.
5. `src/server.c` and `src/json.c` — how a request reaches the core.
6. `src/cli.c` — the same core without HTTP.
7. `tests/test_failure.c` — how the safety claims are tested.
8. `web/app.js` — how the dashboard calls the API.

### 9.2 File-by-file

#### `src/main.c`

Parses `serve`, `cli`, `version`, and `help`. Builds the store, the snapshot
manager, optionally restores the latest snapshot, optionally seeds demo data,
creates the server, starts it, and waits for Ctrl+C. This is the best file to
open first if you want the process lifecycle.

#### `src/hashmap.c` / `hashmap.h`

A chained hash map. Each `KvEntry` owns copies of the key and value, stores a
64-bit FNV-1a hash, and points to the next entry in its bucket. The map starts
with 16 buckets and doubles when the next insert would exceed 75% load. Resizing
rehashes every entry. `kvs_map_clone` is what makes snapshots independent of the
live map.

Point at: `hash_bytes`, `map_resize`, `kvs_map_set`, `kvs_map_clone`.

#### `src/store.c` / `store.h`

The thread-safe boundary. It owns the `KvMap` and a `KvsMutex`. Every public
operation validates its input, locks, calls the map, and unlocks. It also
produces sorted `KvItem` arrays for the API and performs the whole-state swap on
restore.

Point at: `kvs_validate_key`, `kvs_store_set`, `kvs_store_snapshot`,
`kvs_store_replace_all`.

#### `src/snapshot.c` / `snapshot.h`

The largest module. It contains:

- `kvs_snapshot_encode` — map to `KVSN` bytes;
- `kvs_snapshot_decode` — bytes to a new map, with every check;
- `kvs_snapshot_read_file` / `write_file` — file wrappers;
- the manager: directory creation, stale `.tmp` cleanup, unique names, create,
  restore, restore-latest, listing.

Point at: the checksum comparison in `kvs_snapshot_decode`, the temp-file path in
`kvs_platform_write_atomic`, and the manager lock in
`kvs_snapshot_manager_create`.

#### `src/platform.c` / `platform.h`

The portability layer. On Windows it uses `CRITICAL_SECTION`, `CreateThread`,
Winsock, `_commit`, and `MoveFileExA`. On POSIX it uses pthreads, BSD sockets,
`fsync`, and `rename`. It also implements directory creation, file listing,
timestamps, signals, and the failure hooks.

Point at: `kvs_platform_write_atomic` and `kvs_platform_fsync_dir`.

#### `src/server.c` / `server.h`

A small HTTP/1.1 server. It accepts one connection, reads one request, routes
it, writes one response, and closes the socket. It serves the REST API under
`/api/` and the dashboard files from `web/`. It enforces the 16 KiB header and
2 MiB body limits.

Point at: `handle_get`, `handle_post`, `handle_delete`, `read_request`,
`connection_thread`.

#### `src/json.c` / `json.h`

A bounded parser for flat JSON objects. It extracts string fields, tracks
whether a field is a string, rejects malformed input, and escapes output. It is
not a general JSON library, and that is intentional: the API only needs a small,
auditable subset.

Point at: `kvs_json_parse_object`, `kvs_json_append_string`.

#### `src/cli.c` / `cli.h`

The terminal interface. It uses the same `KvStore` and `KvSnapshotManager` as the
server, but without HTTP. It tokenises a line, handles quoted values, and
dispatches commands.

Point at: the command chain around `set`, `snapshot`, and `restore`.

#### `src/sha256.c` / `sha256.h`

A from-scratch SHA-256 implementation with init/update/final and a one-shot
helper. It is used for the snapshot trailer.

#### `src/utf8.c` / `utf8.h`

Strict UTF-8 decoding. It rejects overlong forms, surrogate code points, and
values above U+10FFFF. The store uses it for keys and values; snapshot decoding
uses it again.

#### `src/buffer.c` / `buffer.h`

A growable byte buffer with NUL termination. It builds JSON responses, HTTP
headers, and formatted strings without fixed-size `sprintf` buffers.

#### `src/util.c` / `util.h`

Small helpers: duplicate strings, ASCII case-insensitive compare, parse an
unsigned 32-bit number, format numbers with commas, check a suffix.

#### `src/error.c` / `error.h`

`KvsError` carries a code and a 512-byte message. Every fallible function
returns `0` on success and `-1` on failure, and fills the error. The server maps
codes to HTTP statuses.

#### `web/`

`index.html`, `style.css`, and `app.js`. The dashboard fetches `/api/status`,
`/api/entries`, and `/api/snapshots`, renders with `textContent`, and sends
CRUD, snapshot, and restore requests. It has no framework and no build step.

### 9.3 What to say for each file

Use this formula:

> "This file owns **X**. The critical operation is **Y**. If it fails, **Z**
> happens."

Example for `platform.c`:

> "This file owns the operating-system boundary. The critical operation is the
> temp-file write followed by `fsync` and atomic rename. If any step fails, the
> temp file is removed and the final snapshot name is never published."

---

## 10. Concurrency and failure model

### 10.1 The two mutexes

**Store mutex.** Protects the hash map. It is held for lookups, inserts,
deletes, clones, and the final swap. It is never held while writing to disk.

**Manager mutex.** Protects the snapshot directory and the create/restore
sequence. It is held during file I/O, which means two snapshots cannot run at
once. That is a deliberate trade-off: simpler, deterministic behaviour at the
cost of snapshot parallelism.

Normal CRUD does not need the manager mutex, so the dashboard stays responsive
while a snapshot is being written.

### 10.2 Error model

| Code | Meaning | Typical HTTP |
| --- | --- | --- |
| `KVS_OK` | Success | 200/201 |
| `KVS_ERR_VALIDATION` | Bad key, value, or file name | 400 |
| `KVS_ERR_NOT_FOUND` | Missing key, file, or route | 404 |
| `KVS_ERR_CORRUPT` | Bad magic, version, length, UTF-8, checksum, duplicate | 422 |
| `KVS_ERR_WRITE` | Disk write, `fsync`, or rename failed | 500 |
| `KVS_ERR_SNAPSHOT` | Other snapshot operation failed | 500 |
| `KVS_ERR_IO` | Generic file or socket I/O | 500 |
| `KVS_ERR_NOMEM` | Allocation failed | 500 |
| `KVS_ERR_INTERNAL` | Unexpected inconsistency | 500 |

The error message is for humans. The code is for the HTTP layer and tests.

### 10.3 What can fail, and what happens

| Failure | Live store | Snapshot directory |
| --- | --- | --- |
| Allocation during copy | Unchanged | Unchanged |
| Disk full during write | Unchanged | Temp removed |
| `fsync` failure | Unchanged | Temp removed |
| Rename failure | Unchanged | Temp removed |
| Corrupt file on restore | Unchanged | File left for inspection |
| Missing file on restore | Unchanged | Unchanged |
| Duplicate key in file | Unchanged | File rejected |
| Invalid UTF-8 in file | Unchanged | File rejected |
| Trailing bytes in file | Unchanged | File rejected |

---

## 11. Tests: what they prove

### 11.1 Structure

The project uses a small custom harness (`tests/test_main.c`) with assertion
macros. Each test function prints its scenario and increments a global check
counter.

| File | Functions | Focus |
| --- | ---: | --- |
| `tests/test_store.c` | 13 | CRUD, validation, Unicode, clone isolation, concurrency |
| `tests/test_snapshot.c` | 27 | Round-trips, every malformed-file branch, names, limits |
| `tests/test_failure.c` | 9 | Injected write, `fsync`, rename, read failures; stale temp cleanup |
| `tests/test_json.c` | 11 | Parsing, escaping, malformed input, limits |
| `tests/test_api.c` | 18 | REST CRUD, status codes, snapshots, restore, 404/405, traversal |
| **Total** | **78** | **1,114 assertions** |

### 11.2 Failure injection

The tests set `KVS_FAIL_WRITE`, `KVS_FAIL_FSYNC`, `KVS_FAIL_RENAME`, and
`KVS_FAIL_READ` to force specific failures. They then assert:

- the call returns the expected error;
- no final snapshot appears;
- the live store still contains the original data;
- a later successful operation still works.

This is stronger than only testing the happy path: it proves the cleanup paths
are exercised.

### 11.3 Important scenarios

- A snapshot round-trips exactly, including multi-byte UTF-8.
- A file truncated at each region is rejected.
- A bad magic, bad version, bad count, bad length, bad UTF-8, duplicate key, and
  trailing byte are each rejected.
- A failed restore leaves the live map unchanged.
- Concurrent readers and writers do not corrupt the map.
- Two concurrent snapshots produce valid, separate files.
- A stale `.tmp` file is removed at startup.
- Path traversal in a restore name is rejected.
- The API returns the documented status for every error class.

### 11.4 What the tests do not prove

- Real power loss on every filesystem and disk controller.
- Behaviour under two processes sharing one directory.
- Security against an attacker who can rewrite files.
- Performance at the 100,000-entry limit.
- Correctness on compilers other than the CI toolchains.

Say this before the doctor asks. It shows maturity.

---

## 12. API and CLI quick reference

### 12.1 REST endpoints

| Method | Path | Purpose |
| --- | --- | --- |
| `GET` | `/api/health` | Liveness and version |
| `GET` | `/api/status` | Counts, data directory, latest snapshot, uptime |
| `GET` | `/api/entries` | List all entries, sorted case-insensitively |
| `GET` | `/api/entries/{key}` | Read one entry |
| `POST` | `/api/entries` | Create (`201`) or update (`200`) |
| `DELETE` | `/api/entries/{key}` | Delete one entry |
| `GET` | `/api/snapshots` | List snapshots, newest first |
| `POST` | `/api/snapshots` | Create a snapshot (`201`) |
| `POST` | `/api/restore` | Restore by file name |

### 12.2 Status codes

| Status | When |
| ---: | --- |
| `200` | Successful read, update, delete, or restore |
| `201` | New entry or new snapshot |
| `400` | Malformed JSON, validation error, invalid snapshot name |
| `404` | Missing key, snapshot, or route |
| `405` | Unsupported method such as `PUT` |
| `413` | Body over 2 MiB |
| `422` | Snapshot corrupt or failed integrity checks |
| `500` | Disk, `fsync`, rename, allocation, or internal failure |

### 12.3 CLI commands

`set`, `get`, `del`, `list`, `snapshot`, `snapshots`, `restore`, `status`,
`help`, `quit`. Values with spaces must be quoted.

### 12.4 Two useful commands

```powershell
# What does the server think right now?
Invoke-RestMethod http://127.0.0.1:8090/api/status | ConvertTo-Json -Depth 4

# What files exist?
Get-ChildItem snapshots | Format-Table Name, Length, LastWriteTime
```

---

## 13. A three-pass study plan

### Pass 1 — see it (45 minutes)

- Build, run, and click through the dashboard.
- Create two snapshots and restore one.
- Run the CLI with `--load-latest`.
- Read Sections 1, 4, 5, 6, and 7 of this guide.

Checkpoint: explain the difference between "saved in memory" and "saved in a
snapshot" without looking at notes.

### Pass 2 — read it (90 minutes)

Open the code in the reading order from Section 9:

1. `hashmap.c` — trace one `set` and one `clone`.
2. `store.c` — find every place the mutex is locked and unlocked.
3. `snapshot.c` — trace encode and decode line by line.
4. `platform.c` — trace the temp file, `fsync`, rename, and directory `fsync`.
5. `server.c` — trace `POST /api/entries` from accept to response.
6. `cli.c` — find the command chain.
7. `tests/test_failure.c` — see how each hook forces a failure.
8. `web/app.js` — see the `fetch` calls and `textContent` rendering.

Checkpoint: for each file, say what it owns, the critical operation, and the
failure behaviour.

### Pass 3 — defend it (45 minutes)

- Run the five-minute demo twice with a timer.
- Answer the 25 questions in Section 14 out loud.
- Do one live modification from Section 15.
- Re-read the crash matrix and the restore checklist.

Checkpoint: whiteboard the snapshot protocol from memory, including the order of
`fflush`, `fsync`, rename, and directory `fsync`.

### The ten facts you must know cold

1. The live data is a `KvMap` inside `KvStore`.
2. The map uses chained buckets and 64-bit FNV-1a hashing.
3. One store mutex protects the map; disk I/O happens outside it.
4. A snapshot is a full copy, not a log.
5. The magic is `KVSN`; the version is `1`.
6. All integers in the file are big-endian.
7. The last 32 bytes are SHA-256 of everything before them.
8. The temp file must be in the same directory as the final file.
9. `fsync`/`_commit` is durability; rename is atomic publication.
10. Restore validates everything before swapping the live map.

---

## 14. Twenty-five questions and short answers

**1. What is the project in one sentence?**
An in-memory key–value store in C99 where durability is an explicit snapshot:
the snapshot is written atomically, checksummed, and fully validated before it
can replace live data.

**2. Why C?**
It makes memory ownership, system calls, sockets, threads, and file ordering
visible. There is no runtime or garbage collector hiding the cost. The trade-off
is more responsibility, which the test suite and the small module boundaries
address.

**3. Why not write the whole store to disk on every `set`?**
That would put disk latency on the hot path and still leave a partial file after
a crash. Separating memory from durability keeps writes fast and makes the
failure behaviour explicit.

**4. How is the data stored in memory?**
A chained hash map. Each entry owns a copy of the key and value, caches a
64-bit FNV-1a hash, and links to the next entry in its bucket. The table starts
at 16 buckets and doubles at 75% load.

**5. Is the store thread-safe?**
Yes. `KvStore` owns a mutex. Every map operation locks it. The snapshot path
clones the map under the lock, then releases it before encoding or writing.

**6. Why copy the map before a snapshot?**
To get a consistent point-in-time view without holding the store lock during
disk I/O. Normal reads and writes continue while the copy is written.

**7. What makes the write atomic?**
The data is written to a temporary file in the same directory, flushed,
synchronised, and then published with `rename`/`MoveFileEx`. A reader sees the
old file or the new file, never a partial final file.

**8. Why `fsync` before rename?**
Rename publishes a name. Without `fsync`, the name could be durable while the
file contents are not. The order is: make the contents durable, then publish.

**9. Why `fsync` the directory?**
The rename changes directory metadata. On POSIX, synchronising the directory
makes that change survive a power loss. Windows does not expose the same
directory-handle operation, so the project documents that limitation.

**10. What happens if the process crashes at each step?**
See the crash matrix in Section 6.3. The short version: the old snapshot remains
usable, the temp file is cleaned at the next startup, and a partial file never
gets the final name.

**11. Why must the temp file be in the same directory?**
`rename` is atomic only within one filesystem. A temp file on another volume
would require a copy, which is not atomic.

**12. Why SHA-256?**
It detects truncation and accidental corruption with a 32-byte trailer. It is
not a signature: an attacker who can rewrite the file can recompute the hash.

**13. Why verify the checksum before parsing?**
The checksum protects every length and count in the file. Verifying it first
means the decoder never trusts a corrupt length or count.

**14. How is path traversal prevented?**
Restore accepts a file name, not a path. The name must end in `.kvs` and must
not contain `/`, `\`, a colon on Windows, or be `.`/`..`. The manager joins it
inside the data directory.

**15. How are corrupt lengths handled?**
The decoder checks that the 6-byte entry header fits, that the key is 1–256
bytes, that the value is at most 64 KiB, that key plus value fits in the
remaining body, and that the offset ends exactly at the body length.

**16. Does restore merge or replace?**
Replace. It is rollback semantics. Keys written after the snapshot are
discarded.

**17. How is restore all-or-nothing?**
Decoding builds a new map and validates every entry. Only after all checks pass
does the store swap the new map in under the mutex. Any failure frees the new map
and leaves the old one untouched.

**18. What happens if two snapshots are requested at once?**
The manager mutex serialises them. The second waits until the first has
published its file. Names include microseconds and a counter, so they do not
collide within one process.

**19. What about two processes?**
They are not coordinated. Two processes sharing a snapshot directory could race
on names or restore while the other writes. The supported deployment is one
server process.

**20. Why big-endian?**
It is a fixed, portable byte order. The code uses explicit read/write helpers,
so the format does not depend on the host's native order.

**21. Why a binary format instead of JSON?**
Compactness, fixed-size fields, straightforward bounds checks, and a version
byte. A JSON snapshot would need a second parser and would be larger.

**22. How is Unicode handled?**
Keys and values are validated as strict UTF-8. Overlong forms, surrogates, and
code points above U+10FFFF are rejected. The format stores byte lengths, not
character counts, so multi-byte text round-trips exactly.

**23. What are the limits?**
Key 1–256 UTF-8 bytes, value up to 64 KiB, 100,000 entries per snapshot, 2 MiB
request body, 16 KiB request headers.

**24. What do the tests not prove?**
Real power loss on every filesystem, multi-process coordination, security
against tampering, and performance at the entry limit. The report lists these
limitations openly.

**25. What would you add next?**
A write-ahead log for incremental durability, snapshot retention, authentication
and TLS for non-local use, compression, and benchmarks at the 100,000-entry
limit.

---

## 15. Small live changes if the doctor asks

These are deliberately small and local. Rebuild and run the tests after each one.

### 15.1 Add `GET /api/version`

In `src/server.c`, inside `handle_get` after the health route:

```c
if (strcmp(path, "/api/version") == 0) {
    KvsBuffer body;
    kvs_buf_init(&body);
    if (kvs_buf_printf(&body, "{\"ok\":true,\"version\":\"%s\"}",
                       KVS_VERSION) != 0) {
        kvs_buf_free(&body);
        send_error_json(socket, 500, "internal_error", "Out of memory.");
        return 500;
    }
    send_json(socket, 200, &body);
    kvs_buf_free(&body);
    return 200;
}
```

Why it is safe: it only reads the compile-time version string and writes a
fixed JSON response.

### 15.2 Add a `count` command to the CLI

In `src/cli.c`, add a help line and an `else if` branch next to `list`:

```c
} else if (kvs_ascii_strcasecmp(tokens[0], "count") == 0) {
    size_t total = kvs_store_count(&store);
    printf("%lu entr%s\n", (unsigned long)total,
           total == 1 ? "y" : "ies");
}
```

Why it is safe: `kvs_store_count` takes the store lock and returns a number.

### 15.3 Change the key limit

`KVS_MAX_KEY_BYTES` in `src/store.h` is the single source of truth. Raising it
to 512 is a one-line change; the file format already stores the key length in a
16-bit field, so 512 still fits. Update the tests and the documentation to match.

### 15.4 Add snapshot retention

A simple policy: after a successful create, list the snapshots, and if there are
more than N, delete the oldest. The manager already lists and sorts snapshots;
the missing piece is a deliberate `remove` call. Discuss the policy question
first: deleting the oldest snapshot may delete the only copy of an older state.

### 15.5 What not to change live

- Do not change the checksum order or the rename sequence.
- Do not move the temp file to another directory.
- Do not remove the store lock to "make it faster".
- Do not parse a snapshot before verifying its checksum.

---

## 16. One-page cheat sheet

### The one-breath answer

> KV Snapshot is a thread-safe in-memory key–value store in C99. Reads and writes
> stay in memory. A snapshot clones the map, encodes it into a big-endian `KVSN`
> file with a SHA-256 trailer, writes a temp file, flushes and `fsync`s it,
> renames it atomically, and `fsync`s the directory on POSIX. Restore verifies
> the checksum, magic, version, lengths, UTF-8, and duplicates, builds a new map,
> and swaps it in only if everything is valid. A crash can lose the newest
> snapshot, but it cannot publish a half-written file or partially overwrite live
> data.

### Commands

```powershell
cd "D:\programming\projects\system programming\kv-snapshot"
mingw32-make
mingw32-make test
.\kv-snapshot.exe serve --demo --open --port 8090
.\kv-snapshot.exe cli --data-dir snapshots --load-latest
```

### Snapshot order

```
copy under store lock
→ encode (header + entries + SHA-256)
→ write name.kvs.tmp
→ fflush
→ fsync / _commit
→ rename / MoveFileEx
→ fsync directory (POSIX)
```

### Restore order

```
name check → path inside data dir → regular file
→ read whole file
→ SHA-256 first
→ magic, version, count
→ per-entry lengths, UTF-8, key rules, duplicates
→ exact end
→ swap under store lock
```

### Numbers

`78` test functions, `1,114` assertions, `13` C modules, `KVSN` v1, 32-byte
SHA-256 trailer, key ≤ 256 bytes, value ≤ 64 KiB, 100,000 entries.

### The sentence to end on

> The project is not trying to make disk writes fast. It is trying to make the
> order visible: copy consistently, write privately, synchronise, publish
> atomically, and verify before trusting.

---

## 17. Where to go next

- For the formal story: `docs/REPORT.md` and `KV-Snapshot-Project-Report.pdf`.
- For 30 more questions: `docs/CODE_GUIDE.md` and
  `KV-Snapshot-Code-Discussion-Guide.pdf`.
- For the exact API: `docs/API.md`.
- For a shorter demo checklist: `docs/DEMO.md`.
- For the submission checklist: `docs/SUBMISSION.md`.

If you can run the demo, explain the two paths (request and snapshot), and draw
the crash matrix from memory, you are ready for the discussion.
