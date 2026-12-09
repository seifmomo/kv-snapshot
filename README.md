# KV Snapshot — Atomic Key–Value Store in C

[![CI](https://github.com/seifmomo/kv-snapshot/actions/workflows/ci.yml/badge.svg)](https://github.com/seifmomo/kv-snapshot/actions/workflows/ci.yml)
[![C99](https://img.shields.io/badge/C-99-00599C?logo=c&logoColor=white)](https://en.wikipedia.org/wiki/C99)
[![Dependencies](https://img.shields.io/badge/runtime%20dependencies-none-59e3b3)](#)
[![Tests](https://img.shields.io/badge/tests-78%20functions-59e3b3)](#tests)
[![License](https://img.shields.io/badge/license-MIT-blue)](LICENSE)

A crash-safe, in-memory key–value store written in **C99**. It provides atomic,
checksummed snapshot files, a REST API, a browser dashboard, and an interactive
CLI. The project is deliberately built without third-party libraries: the hash
map, JSON parser, HTTP server, SHA-256 implementation, and platform layer are all
part of the source tree.

![KV Snapshot dashboard](docs/images/dashboard.png)

## Why this project is interesting

Reads and writes touch memory only. Durability is a separate, explicit action:
creating a snapshot. The writer follows a strict protocol:

1. Copy the store while holding its mutex, then release the mutex.
2. Encode the copy into the `KVSN` v1 binary format.
3. Write to a temporary file in the **same directory** as the final snapshot.
4. Flush the C stream and synchronise the file (`fsync` / `_commit`).
5. Rename the temporary file to its final unique name atomically.
6. On POSIX, `fsync` the directory so the rename itself survives a power loss.

Restore is just as careful: read the complete file, verify its length and
SHA-256 trailer, validate magic, version, entry count, every length, UTF-8, and
duplicate keys, build a **new** hash map, and only then swap it into the live
store. A failed restore cannot partially damage live data.

## Features

- Thread-safe store built on a chained hash map and an explicit mutex
- Win32 `CRITICAL_SECTION` / threads on Windows; POSIX pthreads elsewhere
- Binary `KVSN` v1 format with magic, version, big-endian lengths, and SHA-256
- Atomic write: same-directory temp file → flush → `fsync` → rename → directory
  `fsync`
- Safe restore with full validation before a single reference swap
- Path-traversal protection for snapshot names
- Stale `.tmp` cleanup at startup
- Browser dashboard in plain HTML, CSS, and JavaScript
- REST API served by a small hand-written HTTP/1.1 server
- Interactive CLI using the same core as the API
- 78 test scenarios and 1,114 assertions, including injected I/O failures
- GitHub Actions CI on Windows and Ubuntu

## Build

Requirements:

- A C99 compiler (`gcc`, `clang`, or MinGW-w64)
- `make` (Windows: `mingw32-make`)
- No third-party C libraries

### Windows (MinGW)

```bat
mingw32-make
kv-snapshot.exe serve --demo --open
```

### Linux / macOS

```bash
make
./kv-snapshot serve --demo --open
```

The dashboard is served at <http://127.0.0.1:8080>. If the browser does not open,
visit that URL manually. Use `--port 8090` if port 8080 is already occupied.

Without demo data:

```bat
kv-snapshot.exe serve
```

Restore the newest snapshot at startup:

```bat
kv-snapshot.exe serve --load-latest
```

| Option | Meaning |
| --- | --- |
| `--host 127.0.0.1` | Bind address (default: localhost only) |
| `--port 8080` | TCP port (`0` selects a free port) |
| `--data-dir snapshots` | Folder for `.kvs` files |
| `--web-root web` | Folder containing the dashboard assets |
| `--load-latest` | Restore the newest snapshot before serving |
| `--demo` | Add sample entries when they are absent |
| `--open` | Open the dashboard in the default browser |

## CLI

```bat
kv-snapshot.exe cli --data-dir snapshots
```

```text
kv> set greeting "hello from the CLI"
created
kv> get greeting
hello from the CLI
kv> snapshot
created snap-20261202-101500-123456.kvs (1 entries, 76 bytes)
kv> snapshots
kv> restore snap-20261202-101500-123456.kvs
restored 1 entries from snap-20261202-101500-123456.kvs
```

Type `help` inside the CLI for all commands. Quoted values may contain spaces.

## Tests

```bat
mingw32-make test
```

On POSIX:

```bash
make test
```

The suite covers:

- store validation, CRUD, Unicode, copy isolation, and concurrent access
- binary format round-trips and every malformed-file branch
- REST CRUD, validation, snapshots, restore, and path traversal
- injected write, `fsync`, rename, and read failures
- corruption/truncation with live state unchanged
- stale temp-file cleanup
- serialized concurrent snapshots and point-in-time consistency

Current result on Windows/MinGW: **78 test functions, 1,114 assertions, 0
failures**.

## API

Base URL: `http://127.0.0.1:8080`

| Method | Path | Purpose |
| --- | --- | --- |
| `GET` | `/api/health` | Liveness check |
| `GET` | `/api/status` | Counts, data directory, latest snapshot |
| `GET` | `/api/entries` | List all entries |
| `GET` | `/api/entries/{key}` | Read one entry |
| `POST` | `/api/entries` | Create/update: `{"key":"…","value":"…"}` |
| `DELETE` | `/api/entries/{key}` | Delete one entry |
| `GET` | `/api/snapshots` | List snapshot files |
| `POST` | `/api/snapshots` | Create a snapshot |
| `POST` | `/api/restore` | Restore: `{"file":"snap-….kvs"}` |

All responses use `{"ok": true, …}` or
`{"ok": false, "error": {"code": "…", "message": "…"}}`.
Validation errors return `400`, missing keys/files `404`, corrupt snapshots
`422`, and storage failures `500`.

```bash
curl -X POST http://127.0.0.1:8080/api/entries \
  -H "Content-Type: application/json" \
  -d '{"key":"owner","value":"Seif"}'

curl -X POST http://127.0.0.1:8080/api/snapshots
curl http://127.0.0.1:8080/api/snapshots
```

The complete contract is in [`docs/API.md`](docs/API.md).

## Snapshot file format (`KVSN` v1)

All integers are big-endian.

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | Magic `KVSN` |
| 4 | 1 | Version (`1`) |
| 5 | 3 | Reserved padding |
| 8 | 4 | Number of entries |
| 12 | … | Entries, sorted by key |
| end−32 | 32 | SHA-256 of all preceding bytes |

Each entry:

| Size | Field |
| --- | --- |
| 2 | Key length in bytes |
| 4 | Value length in bytes |
| key length | UTF-8 key |
| value length | UTF-8 value |

Limits: key ≤ 256 bytes, value ≤ 64 KiB, at most 100,000 entries per snapshot.
Snapshot names are `snap-YYYYMMDD-HHMMSS-microseconds.kvs`; a `-2`, `-3`, …
counter is appended if two snapshots share a microsecond.

## Project structure

```text
kv-snapshot/
├── src/
│   ├── main.c          # command parsing and server startup
│   ├── store.c/.h      # validation, locking, sorted views, whole-state swap
│   ├── hashmap.c/.h    # chained hash map with FNV-1a hashing
│   ├── snapshot.c/.h   # KVSN format, manager, atomic write, safe restore
│   ├── server.c/.h     # HTTP/1.1 server, REST routes, static dashboard
│   ├── json.c/.h       # bounded JSON parser and string escaping
│   ├── cli.c/.h        # interactive terminal client
│   ├── platform.c/.h   # threads, mutexes, sockets, files, time, signals
│   ├── sha256.c/.h     # SHA-256 implementation
│   ├── utf8.c/.h       # UTF-8 validation and decoding
│   ├── buffer.c/.h     # growable byte/string buffer
│   ├── util.c/.h       # string, path, and time helpers
│   └── error.c/.h      # project error codes and messages
├── tests/
│   ├── test_main.c     # harness and shared helpers
│   ├── test_store.c    # 13 scenarios
│   ├── test_snapshot.c # 27 scenarios
│   ├── test_failure.c  # 9 scenarios
│   ├── test_json.c     # 11 scenarios
│   └── test_api.c      # 18 scenarios
├── web/                # index.html, style.css, app.js
├── docs/               # report, viva guide, API, demo, diagrams
├── tools/              # documentation and packaging scripts
├── Makefile
└── .github/workflows/ci.yml
```

## Design notes

- **One store mutex, one snapshot mutex.** The store mutex protects map
  operations and the copy used by a snapshot. The manager mutex serialises
  create/restore so two writers cannot race in the snapshot directory.
- **Copy before snapshot.** `kvs_store_snapshot()` clones the map under the
  store mutex, then releases it. Encoding and disk I/O happen outside the lock,
  so normal reads and writes continue.
- **Checksum before parsing.** The SHA-256 trailer is verified before any entry
  length is trusted. Every length is then bounds-checked against the body size.
- **Same-directory temp file.** `rename(2)` / `MoveFileEx` is atomic only on one
  filesystem, so the temp file must live beside the final snapshot.
- **Whole-state swap on restore.** `kvs_store_replace_all()` validates a private
  map, then swaps the map under the mutex. Restore is a rollback, not a merge.
- **No hidden dependencies.** Every subsystem is in `src/`, which keeps the
  project inspectable and defensible line by line.

## Platform notes

- Windows uses Win32 threads and `CRITICAL_SECTION`; POSIX builds use pthreads.
- Windows durability uses `_commit` on the file and
  `MoveFileExA(..., MOVEFILE_WRITE_THROUGH)` for the rename. Opening a directory
  as a file is not supported on Windows, so the directory `fsync` step is
  skipped there. POSIX performs it.
- The HTTP server is intentionally small and supports the methods used by the
  dashboard and API. It is not a general-purpose web server.

## Limitations

- Single-process, local-only server (no authentication or TLS).
- Snapshot creation blocks other snapshot operations; normal reads and writes
  continue while the file is written.
- No snapshot retention policy (old files are kept deliberately).
- Full-file snapshots; a write-ahead log would be more efficient for a much
  larger data set.
- SHA-256 detects accidental corruption, not malicious tampering.

## Documentation

- **Complete project guide (start here):** [`docs/PROJECT_GUIDE.md`](docs/PROJECT_GUIDE.md) · [PDF](docs/KV-Snapshot-Project-Guide.pdf)
- **Project report (PDF):** [`docs/KV-Snapshot-Project-Report.pdf`](docs/KV-Snapshot-Project-Report.pdf)
- **Code discussion / viva guide (PDF):** [`docs/KV-Snapshot-Code-Discussion-Guide.pdf`](docs/KV-Snapshot-Code-Discussion-Guide.pdf)
- **Presentation:** [`docs/KV-Snapshot-Presentation.pptx`](docs/KV-Snapshot-Presentation.pptx)
- **Demo script:** [`docs/DEMO.md`](docs/DEMO.md)
- **API contract:** [`docs/API.md`](docs/API.md)
- **Team roles:** [`docs/TEAM.md`](docs/TEAM.md)
- **Rebuild PDFs/slides:** `python tools/build_docs.py` (documentation tooling
  only; install `pip install -r requirements-docs.txt`, and keep Chrome or Edge
  available for rendering)

## Team

**Team Lead:** Seif Eldin Mohamed (`692501076`)

| Member | Student ID | Role |
| --- | --- | --- |
| Seif Eldin Mohamed | `692501076` | Team Lead / Integrator |
| Omar abdelghafar | `692400703` | Store Developer |
| Jana Khaled Gamal | `692400701` | Snapshot Writer |
| Mohamed Tarek | `692400751` | Restore & Validation |
| Youssef Hesham | `692400710` | API Developer |
| Adham Ashraf Mahmoud | `692400755` | GUI Developer 1 |
| Jana Khaled Abd El Halim | `692400697` | GUI Developer 2 |
| Mariam Wael | `692400749` | QA Lead |
| Yassmina Ahmed Yasser | `692400277` | QA / Tester |
| Samir Mohamed Samir | `692400757` | Documentation Lead |

Full responsibilities are in [`docs/TEAM.md`](docs/TEAM.md). Contribution
percentages are intentionally pending until the team confirms the final split.

## License

MIT — see [LICENSE](LICENSE).
