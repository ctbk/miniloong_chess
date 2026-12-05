# SQLite catalogs, history, and SD-card policy

Runtime uses SQLite 3.24+, SDL2 and bundled Stockfish 11; Python and networking are
host import tools only. To keep your progress when updating or changing catalogs, see
[history location, updates, and backups](#history-location-updates-and-backups).
For development, see the [SQLite implementation](../src/database.cpp), its
[interface](../src/database.hpp), and the [persistence reference](behavior.md#persistence-and-history).

## Two databases, one query engine

The catalog is immutable content; history belongs to the player, outside the pak.
Joining them by stable **Lichess ID**, not insertion key, preserves progress across
catalog replacement/reordering without copying puzzle content into history. Custom
packs must not reuse an ID for a different puzzle.

Catalogs open with SQLite `mode=ro`. The normal long-lived history reader is also
read-only (`main`), with the catalog attached read-only (`catalog`), so selection
can use both files' indexes. Each save opens a temporary history-only writer,
commits immediately and closes it on success or failure. This avoids retaining
writable SD-card handles during idle play.

Startup creation/recovery/validation uses a writable connection before handing
over to the reader. Read statements finish before saves; no read transaction spans
gameplay. Explicit memory stores retain their original connection. Eligibility,
attempts, rating, activity and streak mutations share the appropriate writer
transaction; caches publish only after successful commit. A finalized attempt
uses one wall-clock instant for its activity and progress timestamps, its local
calendar day, and any rating update or Puzzle Streak completion it records.
Startup run recovery likewise derives its timestamp and local day from one reading.

## Schemas

Catalog and history have distinct `application_id` values. Catalog schema is v4;
history is v15. Runtime rejects unsupported/malformed histories **without modifying
them**; there is no pre-release migration ladder or automatic reset. Back up an old
history, then use a compatible app or `--progress FILE` with a new path. A backup
does not convert a schema. Catalog upgrades are a separate host operation below.

Use the schema definitions in [database.cpp](../src/database.cpp), rather than a
second hand-maintained SQL listing. The seven history tables have these roles:

| Table | Purpose |
| --- | --- |
| `progress` | Per-ID seen/attempt/success summary |
| `activity` | Immutable finalized-attempt events and post-attempt rating snapshots |
| `player_state` | Player rating/calibration, Day streak and presented-puzzle restoration |
| `preferences` | Explicitly saved choices; read once and cached |
| `streak_runs` | Finished positive-score Puzzle Streak summaries |
| `active_streak` | Current run position and score |
| `active_streak_puzzles` | Entire fixed run sequence, durable before play |

The app is the only supported history writer. Preference ranges are enforced by
SQLite CHECK constraints, not rechecked on load. The single-row preference read
still rejects missing rows, non-integer numeric values (SQLite affinity is not
STRICT), and malformed theme encoding. Disabling CHECK constraints or replacing
the schema externally is unsupported.

`activity.first_attempt` and `activity.rated` are explicit on new events. Existing
NULL eligibility means **unknown**, not false or something to reconstruct from
summaries. Keep full-precision historical ratings even for unrated/unknown events;
do not recalculate old snapshots. Current-catalog joins supply ratings/themes for
History/performance; missing IDs must not erase historical events.

`player_state.last_rated_at` advances only in a successful rated transaction.
Inactivity adds uncertainty, not rating decay or renewed calibration; a NULL
timestamp establishes a baseline without invented aging. Detailed numeric
contracts live in [selection and rating reference](behavior.md#selection-and-rating)
and [rating.hpp](../src/rating.hpp), with independent numeric references in
[controller tests](../tests/test_controller.cpp).

Statistics-write failures warn once and disable writes for that session; gameplay
continues. History-open/directory failures may use warned in-memory history.
Incompatible/malformed history and catalog/schema/query errors remain fatal;
do not disguise corruption as an invalid chess row or silently repair statistics.

### Indexed selection

Catalog indexes serve different orderings: rating/key, random-order/key,
streak-band/random-order/key, and exact-token theme/rating/key. Theme rows deliberately
duplicate rating for covering seeks. Shuffle keys are reproducible domain-separated
63-bit ID hashes; collisions use insertion keys as tie-breakers.

- Auto Adjust seeks at most 15 eligible keys on each side of the difficulty target,
  distance-sorts at most 30, then shuffles at most 15. Invalid windows advance tuple
  cursors; no growing exclusion list or catalog-wide random sort.
- Random seeks above one random pivot, then wraps at most once through the disjoint
  at/below range. Gap-weighted hash traversal is approximately, **not exactly**,
  uniform; restrictive filters can still require long scans.
- When regular selection exhausts valid unattempted candidates, its indexed random
  fallback includes attempted puzzles from the same filtered pool and warns once
  per pool/session. Explicit browsing remains deterministic.
- ID/catalog browsing uses keyset paging, not OFFSET. Preserve actual ordered
  values when skipping malformed rows; do not truncate keys and revisit bad content.

These are bounded-memory/index policies, not a constant-time promise. The
[database tests](../tests/test_database.cpp) check plans and SQLite VM budgets.
Runtime validates one fetched puzzle at a time; offline `--validate-db` is strict.
Invalid chess content is skipped with bounded logging; SQL errors are not.

Catalog v4 requires the picker index: `picker_ratings` stores counts by integer
rating; `picker_themes` stores one uncompressed bitmap per exact theme token.
The host builder ranks puzzles by `(rating,puzzle_key)` and sets bit `i % 8`
of byte `i / 8` for zero-based rank `i`, with zero padding. Bitmaps come from
`puzzle_themes`, not the display string. Strict `--validate-db` compares the
index to its source rows. The catalog still uses the same indexes to select puzzles.

The picker loads rating counts and individual bitmaps on demand. It ORs selected
themes (so overlaps count once), reuses the union for rating edits, and popcounts
the slice given by rating-prefix offsets. It holds the current union plus up to
2 MiB of recently used bitmap payloads (at most 16 themes). Attempts still start
from progress and seek catalog IDs; nearby availability subtracts nearby
attempts. Explicit seen/unseen filters retain SQL counts because their
denominators depend on live history. The app loads theme tokens once per session
and only refreshes the nearby count on overview entry or after editing filters.

### Puzzle Streak selection

One pivot traverses the fixed bands/quotas in
[src/streak_bands.def](../src/streak_bands.def), independent of training filters,
history and player rating. There are no theme exclusions. Direct per-band indexed
seeks stop at quota without availability probes or unrelated-band traversal.
Skip leading empty bands; after starting, take the first short band and stop.
The retained ladder is rating-ordered with pivot-relative tie-breaking.

Persist the entire sequence before play. Solves atomically record unrated
progress/activity and advance the run; invalid saved IDs skip without replacement.
Finishing atomically writes a positive-score summary and removes active state.
This preserves the exact current puzzle across power loss, rather than regenerating
a supposedly equivalent ladder. Run/dialog/input rules belong to
[Puzzle Streak behavior reference](behavior.md#puzzle-streak).

### Upgrade existing exported catalogs

Exit every app reading the catalog first:
```sh
python3 tools/upgrade_puzzle_db.py catalogs/puzzles-100000.sqlite3 catalogs/puzzles-50000.sqlite3
```

The host tool upgrades v1–v3 to v4 through a temporary sibling SQLite backup,
builds the picker index, validates integrity and atomically replaces the original.
It preserves IDs, insertion keys, content, file permissions and existing shuffle
keys; failure leaves the original intact and v4 is a no-op. Runtime only opens
v4 catalogs and never upgrades them. Rebuild old pak ZIPs explicitly; do not pair
older executables with upgraded files. No history change is required.

## “Never seen” versus “never attempted”

Seen records presentation, not effort. A clean unfinished visit remains eligible
on restart/exit; moving a cursor or trying an illegal destination is not an attempt.
A clean solve, legal mistake, confirmed Hint/Solution or confirmed unsolved Next
finalizes one encounter. Later completion/Restart on that same visit cannot rewrite
its outcome or add another event. Leaving and revisiting creates another encounter,
but not another first-ever rating/Day-streak opportunity.

This distinction supports durable puzzle identity without saving every move.
Normal presentation saves seen status and restoration identity together; relaunch
restores an unattempted puzzle from its beginning, not its partially played board.
Catalog/filter changes and explicit browsing can override that restoration.

`--unseen` and `--unattempted` differ; `--seen` alone retains the normal attempt
filter. `--attempted`/`--all-puzzles` explicitly permit revisits. Theme tokens match
exactly (union without duplicates); inclusive rating limits intersect that union.
Knowing a selected theme is a clue, so theme-restricted first attempts are unrated;
rating-only limits are not. Capture eligibility at draw time, not after preference
changes. Review/Puzzle Streak have their own eligibility contracts.

History, Calendar, rating trend and theme performance are read-only projections
of finalized events, fetched on entry/explicit refresh and cached through navigation.
They must not infer unknown eligibility, issue per-frame queries or write daily
summaries. Selection/viewport state is not persistent gameplay state.

## SD-card configuration and write budget

| Setting | Policy and reason |
| --- | --- |
| Catalog | Read-only; build indexes/stats offline, no runtime VACUUM/import |
| History | Read-only reader, temporary writer per save |
| Pages/cache | 4096-byte pages; catalog/history cache targets 4 MiB/1 MiB, not total-memory caps |
| Mapping/temp | `mmap_size=0`; temporary storage in memory |
| Journal | `PERSIST`, capped at 64 KiB, to avoid create/unlink churn |
| Durability | `synchronous=FULL`; attempt/rating/activity/streak changes atomic |
| Contention | Zero timeout; no event-thread retries or polling |

WAL adds files/checkpoint management without a need for concurrent writers.
Do not disable journaling/fsync for speed. A retained journal is not an open writer.
SQLite cannot guarantee against faulty SD controllers/filesystems; keep backups.

Normally one transaction records presentation and another finalizes the encounter;
preferences and run transitions are explicit additional saves. No per-frame,
cursor, animation or per-move writes. A transaction may write many pages—this
is not a promise of one physical SD write. Concurrent app-instance claiming is
unsupported. [Connection tests](../tests/test_progress_connections.cpp) verify
handle lifetimes, durability calls, rollback and cache consistency.

## History location, updates, and backups

`--progress FILE` overrides the location (`:memory:` disables disk history). The Leaf
launcher chooses, in order:

1. `$USERDATA_PATH/PocketChess/progress.sqlite3`
2. `$SHARED_USERDATA_PATH/PocketChess/progress.sqlite3`
3. `$HOME/.userdata/shared/PocketChess/progress.sqlite3`

The app creates the parent directory if needed. Progress stays on persistent
storage even though the [launcher](leaf.md#how-the-launcher-works) stages the
executables under `/tmp`.

The [RG35XX stock launcher](rg35xx.md#install-or-update) keeps history at
`PocketChess-Test/progress.sqlite3` at the card root, separate from `Roms/APPS/`.

When a launcher does not specify a path, the app tries `USERDATA_PATH`,
`SHARED_USERDATA_PATH`, then `$XDG_DATA_HOME/pocket-chess`; finally macOS uses
`$HOME/Library/Application Support/PocketChess` and Linux uses
`$HOME/.local/share/pocket-chess`. Replays, smoke tests, and validation default to
in-memory history unless `--progress` explicitly requests a file. Ordinary play
warns if durable history cannot be opened/written, rather than exiting or pretending
that session-only statistics were saved to disk.

To update a catalog, **exit the app first**, replace the catalog or pak, and retain
the separate history directory. Do not replace a catalog while an app is reading it.
To back up history, exit cleanly and copy `progress.sqlite3`; leave its normal
`-journal` file alone. After a crash, let SQLite reopen/recover before making an
ordinary file copy. Use SQLite's backup API/tooling for a live backup, not a raw
copy of an open database. Uninstalling the pak intentionally preserves history.

For native development, these host-only targets use SQLite's backup API:

```sh
make backup-progress    # snapshot current history to progress.backup.sqlite3 beside it
# Close the app before restoring: it caches history/rating/preferences in memory.
make restore-progress   # overwrite current history with that backup
```

They use the same environment/path precedence as the app (on macOS, normally
`~/Library/Application Support/PocketChess/progress.sqlite3`). Re-running backup
replaces the previous backup. Restore replaces all progress, activity, rating,
preferences and resume state with the snapshot, without migration/recalculation;
the backup is unchanged. Missing/invalid sources fail rather than creating empty
history. Backups include committed WAL contents and do not copy/delete journals.
`:memory:` sessions have no disk progress to back up.

For a custom `--progress FILE` location or a different backup filename:

```sh
make backup-progress PROGRESS='/path/to/progress.sqlite3' PROGRESS_BACKUP='/path/to/backup.sqlite3'
make restore-progress PROGRESS='/path/to/progress.sqlite3' PROGRESS_BACKUP='/path/to/backup.sqlite3'
```

`PROGRESS_BACKUP` defaults to `<progress stem>.backup.sqlite3` beside the selected
progress file. These commands operate locally, not on the handheld, and need no app
build. Their tests use isolated fixture databases and never the real player's history.

## Build/import and validate on the development computer

Native app builds generate `data/puzzles.sqlite3` inside the build directory
from the tracked `data/starter.tsv`. Tests keep their separate ten-puzzle fixture.
Keep downloaded source archives and manually exported puzzle packs in the
Git-ignored `catalogs/` directory, separate from CMake outputs in `build/` and
from player progress. If upgrading an existing checkout, move the archive
and its HTTP sidecar from `build/puzzle-import/` and the exported
`build/puzzles-*.sqlite3` packs you want to keep into `catalogs/`; no re-import
is needed.

No download is implicit. Runtime accepts SQLite, not TSV. For an existing source:
```sh
python3 tools/build_puzzle_db.py data/sample.tsv build/sample.sqlite3
python3 tools/import_puzzles.py /path/to/puzzles.csv catalogs/puzzles.sqlite3 \
  --limit 100000 --min-rating 800 --max-rating 2000
./build/release/pocket-chess --validate-db catalogs/puzzles.sqlite3
./build/release/pocket-chess --pack catalogs/puzzles.sqlite3 --progress :memory:
```

The basic importer takes first matching rows, not a random sample. Builders check
structure, duplicates and SQLite integrity, then replace the output atomically
only on success. **Run app `--validate-db` before deployment**: SQLite integrity
does not establish chess legality. It uses production legality without SDL video
or materializing the catalog.

Desktop launches use the generated 10,000-puzzle starter catalog by default.
Choose another catalog with `--pack FILE` (or `DEV_CATALOG=FILE` for `make dev`).
Leaf packaging still requires the prepared catalog: the default accepts 1,000,000–1,002,000 rows for
optional enrichment; `tools/package_leaf.py --catalog FILE` permits another
nonempty catalog. Missing package defaults fail rather than downloading or
falling back silently. See
[Leaf packaging](leaf.md#package-and-install).

### Puzzle import pipeline

[tools/puzzle_pipeline.py](../tools/puzzle_pipeline.py) separates download, statistics
and export. Only `--download` accesses the network. CSV needs standard-library
Python; compressed CSV needs the optional host `zstandard` package.
If preparing that environment deliberately, use `uv sync --locked` and `uv run`:
```sh
# Explicit network operation; not a build/test prerequisite.
uv run tools/puzzle_pipeline.py --download

# Existing archive, filtered statistics and representative export.
uv run tools/puzzle_pipeline.py --min-popularity 80 --limit 50000 --seed 42 \
  --stats --export catalogs/sample-50000.sqlite3

# Existing plain CSV needs no compressed-input dependency.
python3 tools/puzzle_pipeline.py --source /path/to/puzzles.csv --stats \
  --export catalogs/local.sqlite3
```

Default input is `catalogs/lichess_db_puzzle.csv.zst`. Keep its
`.http.json` sidecar for conditional HTTP reuse; interrupted/failed downloads do
not replace the old archive. Changed input/URL or invalid validators require a
fresh transfer. Stats/exports never download implicitly.

Normal selection uses RD <=78 by default and an optional inclusive popularity
cutoff. `--max-rd` (`--max_rd`) overrides RD; filters intersect before sampling.
No implicit difficulty/count limit applies. Malformed required fields fail,
rather than passing filters. Quality filters are import-time decisions; RD and
popularity do not become runtime columns or tie-breakers.

#### Upper-band export supplement

Pipeline exports add up to 1,000 **new** IDs from each of 2500–2649 and 2650–2799,
using RD <=82 and the same popularity filter. Independent seeded reservoirs leave
the normal sample/RNG unchanged; no theme exclusions. Shortfalls are reported.
The basic importer/sample builder does not enrich.

A standalone normal limit N can yield N+2,000 rows. In a nested family, enrich only
the largest pool; children keep requested sizes and may inherit RD 79–82 additions.
Statistics/JSON distinguish normal, supplemental and final counts. Existing exports
change only when explicitly rebuilt.

#### Stratified random export limits

`--limit N --export DB` samples without replacement, unlike the first-N importer.
Difficulty-bin proportions take priority; full-tag-set strata approximate tag
prevalence without duplicating multi-tag puzzles. Tag marginals are not exact,
especially for tiny samples/rare tags. `--seed` reproduces membership for the same
input/filter/limit; output retains original source order.

Streaming passes retain stratum counters and stage selected records in SQLite,
not a million-row in-memory reservoir. Only the bounded supplement is held in
memory. Read through EOF so late structural errors or changed sources fail before
publication. `--stats` with export describes final output; without export it
describes normally filtered source. Consult `--help` and
[pipeline tests](../tests/test_puzzle_pipeline.py) for option/report details.

#### Multiple nested sizes in one command

```sh
uv run tools/puzzle_pipeline.py --min-popularity 80 \
  --limit 10000,50000,100000,500000,1000000 --seed 42 --stats \
  --export catalogs/puzzles.sqlite3
```

Writes `puzzles-10000.sqlite3`, etc. `--sizes` aliases `--limit`;
`--export 'catalogs/puzzles-{size}.sqlite3'` controls naming. Children are subsets
of every larger output, sampled from enriched parents. Reproducibility requires
the same **complete size list**; independent smaller exports are not nested.
Reserve disk space for staged records and the entire output family.

All construction finishes before publishing. **Each file replacement is atomic,
but the family is not one filesystem transaction**: publication failure can leave
a partly updated family. Quit apps before replacing catalogs; validate each final
catalog before deployment. Large distribution checks are
[separately opt-in](testing.md#import-pipeline-checks).
