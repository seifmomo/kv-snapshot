# Demo Script

A reliable 5–7 minute demo for the doctor. Commands are shown for Windows
(PowerShell); Linux/macOS equivalents use `make` and `./kv-snapshot`.

## 0. Before the room

```powershell
cd "D:\programming\projects\system programming\kv-snapshot"
Remove-Item -Recurse -Force snapshots -ErrorAction SilentlyContinue
mingw32-make test
mingw32-make
kv-snapshot.exe serve --demo --open
```

Keep a second terminal open in the project folder.

## 1. Show the interface (1 minute)

1. Point out the sidebar: **keys**, **snapshots**, storage directory, API status.
2. Explain the four steps under **Atomic save**:
   write temp → `fsync` file → rename → `fsync` directory.
3. Show the six demo entries. Say clearly:

> Reads and writes are in memory. Durability is a separate operation:
> a snapshot writes a consistent copy in a crash-safe order.

## 2. Live CRUD (1 minute)

1. Click **New entry**.
2. Key: `demo_owner`, value: `Seif Eldin Mohamed`.
3. Save. The key appears immediately.
4. Click **Edit**, change the value, save.
5. Point out that the change is **not** on disk yet. This is the point of a
   snapshot.

## 3. Snapshot (1 minute)

1. Click **Create snapshot**.
2. Show the new file in the **Snapshots** card.
3. In the second terminal:

```powershell
Get-ChildItem snapshots
Format-Hex (Get-ChildItem snapshots\*.kvs | Sort-Object Name | Select-Object -Last 1).FullName | Select-Object -First 6
```

Point out the first four bytes: `4B 56 53 4E` = `KVSN`.
The last 32 bytes are the SHA-256 trailer.

## 4. Change data, then restore (1 minute)

1. Delete `team_lead` and `course` in the GUI.
2. Add a new key `after_snapshot` with the value `this write is not in the snapshot`.
3. Show that the store lost two keys and gained one, while the snapshot still
   holds the original six plus `demo_owner`.
4. Click **Restore** on the snapshot and confirm.
5. Show that `team_lead` and `course` are back, `demo_owner` is still there
   because the snapshot captured it, and `after_snapshot` is gone.

Say:

> Restore replaces the live state with the snapshot's point-in-time state.
> It is a deliberate rollback, not a merge. A write made after the snapshot
> disappears; a key that was in the snapshot returns.

## 5. Corrupt a snapshot (2 minutes)

This is the strongest part of the demo. Create a snapshot first, then corrupt
one byte in a copy **outside** the live file, or corrupt the latest file after
noting that the live store is safe.

```powershell
$file = (Get-ChildItem snapshots\*.kvs | Sort-Object LastWriteTime | Select-Object -Last 1).FullName
$bytes = [System.IO.File]::ReadAllBytes($file)
$bytes[$bytes.Length - 1] = $bytes[$bytes.Length - 1] -bxor 0xFF
[System.IO.File]::WriteAllBytes($file, $bytes)
```

1. In the GUI, click **Restore** on that file.
2. The dashboard shows a red error: **“Checksum does not match; the file is corrupted.”**
3. Show that the live entries are still there.
4. Say:

> The checksum is checked before any length field is trusted. Parsing builds a
> new hash map. Only a fully valid snapshot is swapped in. A failed restore
> cannot partially destroy live state.

5. Delete the corrupt file so the demo can continue:

```powershell
Remove-Item $file
```

## 6. Show the tests (1 minute)

```powershell
mingw32-make test
```

Highlight the failure-injection tests by name:

- `fsync failure keeps the old snapshot and cleans temp`
- `rename failure keeps the old snapshot and cleans temp`
- `corrupt restore leaves the live store untouched`
- `concurrent creates are serialized and all valid`
- `a snapshot is a point-in-time copy`

Current result: **78 test functions, 1,114 assertions, 0 failures**.

The failure tests use environment hooks in the platform layer:
`KVS_FAIL_WRITE`, `KVS_FAIL_FSYNC`, `KVS_FAIL_RENAME`, and `KVS_FAIL_READ`.
No test-only branches exist in the snapshot protocol itself.

## 7. Optional: restart with the latest snapshot

Stop the server with `Ctrl+C`, then:

```powershell
kv-snapshot.exe serve --load-latest --open
```

The newest snapshot is restored before the server starts serving.

## Recovery if something goes wrong

```powershell
# Stop the server first (Ctrl+C), then start clean:
Remove-Item -Recurse -Force snapshots
kv-snapshot.exe serve --demo --open
```

If port 8080 is busy:

```powershell
kv-snapshot.exe serve --demo --port 8090 --open
```

If the browser does not open, visit the URL printed in the terminal.

## What to say if asked “why C?”

> The assignment requires C, and C is the right language for the subject:
> the project shows the actual operating-system primitives instead of hiding
> them behind a runtime. I manage the hash map, buffers, file descriptors,
> `fsync`/`_commit`, rename atomicity, byte order, and error paths directly.
> The platform layer isolates the only non-portable parts: Win32 threads and
> sockets versus pthreads and POSIX sockets. The snapshot protocol itself is
> plain C99 and shared by both builds.

## What not to claim

- Do not say “the data is saved automatically.” It is not: a snapshot is an
  explicit operation.
- Do not say “the snapshot is always atomic everywhere.” `rename` is atomic on
  one filesystem; that is why the temp file is in the same directory.
- Do not say “the checksum makes the file secret.” It detects accidental
  corruption; it is not encryption or authentication.
- Do not say “the process can never lose a write.” A write is in memory until a
  snapshot succeeds.
