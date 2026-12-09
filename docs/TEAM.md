# Team Roles and Contributions

> **Team:** Seif Eldin Mohamed (team lead) and nine team members, Egyptian
> Chinese University (ECU), Fall 2026. Student IDs and role assignments are
> recorded in [`team.json`](team.json). Contribution percentages are
> intentionally blank until the team confirms the final split.

## Team

| # | Member | Student ID | Role | Main responsibility |
| --- | --- | --- | --- | --- |
| 1 | **Seif Eldin Mohamed** | `692501076` | Team Lead / Integrator | Architecture, integration, core implementation, code review, final delivery |
| 2 | Omar abdelghafar | `692400703` | Store Developer | Hash map, validation, mutex protection, CRUD |
| 3 | Jana Khaled Gamal | `692400701` | Snapshot Writer | Binary encoding, temp file, `fsync`, atomic rename |
| 4 | Mohamed Tarek | `692400751` | Restore & Validation | Decoding, bounds checks, checksum, whole-state swap |
| 5 | Youssef Hesham | `692400710` | API Developer | HTTP parser, routes, JSON validation, status/error codes |
| 6 | Adham Ashraf Mahmoud | `692400755` | GUI Developer 1 | Layout, key/value table, add/edit/delete interactions |
| 7 | Jana Khaled Abd El Halim | `692400697` | GUI Developer 2 | Snapshot/restore controls, status and error display |
| 8 | Mariam Wael | `692400749` | QA Lead | Test plan, edge cases, failure injection, demo rehearsal |
| 9 | Yassmina Ahmed Yasser | `692400277` | QA / Tester | Unit/integration tests, CI, clean-clone build check |
| 10 | Samir Mohamed Samir | `692400757` | Documentation Lead | Report, README, diagrams, demo script |

Every change should be reviewed by at least one other member before merging.

## Deliverables by area

| Area | Files | Evidence |
| --- | --- | --- |
| In-memory store | `src/store.c`, `src/hashmap.c` | `tests/test_store.c` |
| Snapshot format/writer | `src/snapshot.c`, `src/platform.c` | `tests/test_snapshot.c` |
| Restore and failures | `src/snapshot.c`, `src/store.c` | `tests/test_failure.c` |
| JSON layer | `src/json.c` | `tests/test_json.c` |
| REST API | `src/server.c` | `tests/test_api.c` |
| Dashboard | `web/` | screenshot + demo |
| CLI | `src/cli.c` | demo script |
| Platform layer | `src/platform.c` | Windows and POSIX CI builds |
| Documentation | `docs/` | report PDF, code guide, slides |
| CI | `.github/workflows/ci.yml` | green Actions run |

## Contribution percentages

Fill this table after the team confirms the final split. Do not publish numbers
that the team has not agreed on.

| Member | Student ID | Code | Tests | Documentation | Integration | Total |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Seif Eldin Mohamed | `692501076` |  |  |  |  |  |
| Omar abdelghafar | `692400703` |  |  |  |  |  |
| Jana Khaled Gamal | `692400701` |  |  |  |  |  |
| Mohamed Tarek | `692400751` |  |  |  |  |  |
| Youssef Hesham | `692400710` |  |  |  |  |  |
| Adham Ashraf Mahmoud | `692400755` |  |  |  |  |  |
| Jana Khaled Abd El Halim | `692400697` |  |  |  |  |  |
| Mariam Wael | `692400749` |  |  |  |  |  |
| Yassmina Ahmed Yasser | `692400277` |  |  |  |  |  |
| Samir Mohamed Samir | `692400757` |  |  |  |  |  |

## Meeting log template

| Date | Attendees | Decisions | Blockers | Owner |
| --- | --- | --- | --- | --- |
|  |  |  |  |  |
|  |  |  |  |  |
|  |  |  |  |  |

## Suggested split if the team codes together

The project is deliberately layered so ten people can work without editing the
same file:

1. **Store:** `src/hashmap.c`, `src/store.c`, `tests/test_store.c`.
2. **Format:** encode/decode in `src/snapshot.c`, `tests/test_snapshot.c`.
3. **Writer:** `kvs_platform_write_atomic()` and failure tests for `fsync` and
   rename.
4. **Restore:** `kvs_snapshot_manager_restore()` and corruption tests.
5. **API:** routes and HTTP parsing in `src/server.c`, `tests/test_api.c`.
6. **GUI core:** table, add/edit/delete in `web/app.js`.
7. **GUI polish:** snapshots, restore confirmation, errors, responsive CSS.
8. **QA lead:** test matrix, failure injection, acceptance checklist.
9. **QA/tester:** CI, clean-clone test, manual regression.
10. **Docs lead:** report, diagrams, demo script, slides.

The team lead owns the interfaces: `KvStore` functions, the `KVSN` file format,
the API JSON shape, and the error model. Freezing those interfaces early is what
lets everyone work in parallel.
