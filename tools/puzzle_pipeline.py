#!/usr/bin/env python3
"""Download, inspect, and export the Lichess puzzle database (host tooling only)."""
import argparse
from collections import Counter
from contextlib import closing
import csv
from dataclasses import dataclass, field
import json
from http.client import HTTPException
from pathlib import Path
import random
import sqlite3
import sys
import tempfile
from typing import Optional
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen

if __package__:
    from .import_puzzles import open_csv
    from .puzzle_db import STREAK_BANDS, write_database
else:
    from import_puzzles import open_csv
    from puzzle_db import STREAK_BANDS, write_database


DATABASE_URL = "https://database.lichess.org/lichess_db_puzzle.csv.zst"
DEFAULT_SOURCE = Path(__file__).resolve().parents[1] / "catalogs/lichess_db_puzzle.csv.zst"
CATALOG_FIELDS = ("PuzzleId", "FEN", "Moves", "Rating", "Themes")
DIFFICULTY_BIN_WIDTH = 250
DEFAULT_MAX_RD = 78
SUPPLEMENTAL_MAX_RD = 82
SUPPLEMENTAL_PER_BAND = 1000
SUPPLEMENTAL_BANDS = tuple((low, high) for low, high, _ in STREAK_BANDS[-2:])


def file_stamp(path):
    stat = path.stat()
    return {"size": stat.st_size, "mtime_ns": stat.st_mtime_ns}


def download_latest(destination, url=DATABASE_URL):
    """Conditional GET with persistent validators; atomically publish complete files.

    A cache entry only applies to the URL and local file that produced it. Without
    an upstream ETag/Last-Modified, a fresh transfer is required to prove freshness.
    """
    destination = Path(destination)
    destination.parent.mkdir(parents=True, exist_ok=True)
    metadata_path = destination.with_name(destination.name + ".http.json")
    metadata = {}
    try:
        cached = json.loads(metadata_path.read_text(encoding="utf-8"))
        if (isinstance(cached, dict) and cached.get("url") == url
                and cached.get("file") == file_stamp(destination)):
            metadata = cached
    except (OSError, ValueError):
        pass
    headers = {"User-Agent": "PocketChess-puzzle-import", "Accept-Encoding": "identity"}
    for key, header in (("etag", "If-None-Match"), ("last_modified", "If-Modified-Since")):
        if isinstance(metadata.get(key), str) and metadata[key]:
            headers[header] = metadata[key]
    try:
        response = urlopen(Request(url, headers=headers), timeout=60)
    except HTTPError as error:
        if error.code == 304 and ("If-None-Match" in headers or "If-Modified-Since" in headers):
            error.close()
            return False
        raise
    with response:
        if response.status != 200:
            raise ValueError(f"Unexpected download HTTP status: {response.status}")
        with tempfile.TemporaryDirectory(prefix=".puzzle-download-", dir=destination.parent) as folder:
            temporary = Path(folder) / "archive"
            size = 0
            with temporary.open("wb") as output:
                while True:
                    chunk = response.read(1024 * 1024)
                    if not chunk:
                        break
                    output.write(chunk)
                    size += len(chunk)
            expected = response.headers.get("Content-Length")
            if not size or (expected is not None and size != int(expected)):
                raise ValueError("Empty or incomplete puzzle download")
            temporary.replace(destination)
            metadata = {
                "url": url, "file": file_stamp(destination),
                "etag": response.headers.get("ETag"),
                "last_modified": response.headers.get("Last-Modified"),
            }
            temporary_metadata = Path(folder) / "metadata.json"
            temporary_metadata.write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
            temporary_metadata.replace(metadata_path)
    return True


def selected_rows(source, min_popularity=None, max_rd=DEFAULT_MAX_RD, with_position=False):
    """Yield (catalog fields, popularity), retaining source order and exact IDs."""
    if min_popularity is not None and not -100 <= min_popularity <= 100:
        raise ValueError("Minimum popularity must be between -100 and 100")
    if max_rd < 0:
        raise ValueError("Maximum rating deviation must be non-negative")
    with open_csv(Path(source)) as stream:
        reader = csv.DictReader(stream)
        if not (set(CATALOG_FIELDS) | {"Popularity", "RatingDeviation"}).issubset(reader.fieldnames or []):
            raise ValueError("Missing required Lichess CSV columns (including Popularity and RatingDeviation)")
        for row in reader:
            try:
                fields = [row[key] for key in CATALOG_FIELDS]
                rating, popularity = int(row["Rating"]), int(row["Popularity"])
                rd = int(row["RatingDeviation"])
                if rd < 0:
                    raise ValueError("Negative rating deviation")
                if not 0 <= rating <= 4000 or not -100 <= popularity <= 100:
                    raise ValueError("Rating or popularity out of range")
                if any(value is None or any(c in value for c in "\t\r\n\0") for value in fields):
                    raise ValueError("Missing field or unexpected control character")
                if not fields[0] or not fields[1] or len(fields[2].split()) < 2:
                    raise ValueError("Missing puzzle ID, FEN, setup, or solution")
            except (ValueError, TypeError) as error:
                raise ValueError(f"Invalid puzzle at CSV line {reader.line_num}: {error}") from error
            if rd <= max_rd and (min_popularity is None or popularity >= min_popularity):
                # Original CSV positions are comparable across different RD filters.
                yield (fields, popularity, reader.line_num) if with_position else (fields, popularity)


@dataclass
class Distribution:
    lower: int
    upper: int
    width: int
    counts: Counter = field(default_factory=Counter)
    count: int = 0
    total: int = 0
    minimum: Optional[int] = None
    maximum: Optional[int] = None

    def add(self, value):
        self.counts[(value - self.lower) // self.width] += 1
        self.count += 1
        self.total += value
        self.minimum = value if self.minimum is None else min(self.minimum, value)
        self.maximum = value if self.maximum is None else max(self.maximum, value)

    def report(self):
        return {
            "min": self.minimum, "max": self.maximum,
            "mean": self.total / self.count if self.count else None,
            "histogram": [
                {"min": start, "max": min(start + self.width - 1, self.upper),
                 "count": self.counts[(start - self.lower) // self.width]}
                for start in range(self.lower, self.upper + 1, self.width)
            ],
        }


def proportional_quotas(counts, target, rng):
    """Hamilton apportionment: exact total, integer arithmetic, random tied remainders."""
    total = sum(counts.values())
    if not 0 <= target <= total:
        raise ValueError("Sample target exceeds population")
    if not total:
        return {key: 0 for key in counts}
    divisions = {key: divmod(target * count, total) for key, count in counts.items()}
    result = {key: quotient for key, (quotient, _) in divisions.items()}
    order = sorted(counts, key=lambda key: (-divisions[key][1], rng.random()))
    for key in order[:target - sum(result.values())]:
        result[key] += 1
    return result


def stratum(fields):
    return int(fields[3]) // DIFFICULTY_BIN_WIDTH, tuple(sorted(set(fields[4].split())))


@dataclass
class SamplingPlan:
    """Census of the filtered source: counts only, never stored puzzle rows/IDs."""
    source: Path
    min_popularity: Optional[int]
    stamp: dict
    counts: Counter
    tags: Counter
    max_rd: int = DEFAULT_MAX_RD

    @classmethod
    def census(cls, source, min_popularity=None, max_rd=DEFAULT_MAX_RD):
        source = Path(source)
        stamp = file_stamp(source)
        counts, tags = Counter(), Counter()
        for fields, _ in selected_rows(source, min_popularity, max_rd):
            key = stratum(fields)
            counts[key] += 1
            tags.update(key[1])
        if file_stamp(source) != stamp:
            raise ValueError("Puzzle source changed during sampling census")
        return cls(source, min_popularity, stamp, counts, tags, max_rd)

    def quotas(self, limit, rng):
        """Difficulty first, then frequency-ordered tag presence/absence strata.

        Use one systematic random offset per difficulty bin, rather than rounding
        each tag split independently (which systematically loses rare tags).
        Every leaf has its proportional floor/ceil quota and the correct quota
        in expectation. Popular tags have contiguous, minimally fragmented groups.
        """
        if limit < 1:
            raise ValueError("Export limit must be positive")
        bins = {}
        for (difficulty, signature), count in self.counts.items():
            bins.setdefault(difficulty, {})[signature] = count
        bin_counts = {difficulty: sum(groups.values()) for difficulty, groups in bins.items()}
        target = min(limit, sum(bin_counts.values()))
        bin_quotas = proportional_quotas(bin_counts, target, rng)
        tag_order = sorted(self.tags, key=lambda tag: (-self.tags[tag], tag))
        tag_bits = {tag: 1 << (len(tag_order) - index - 1) for index, tag in enumerate(tag_order)}
        result = {}
        for difficulty, groups in bins.items():
            population, target = bin_counts[difficulty], bin_quotas[difficulty]
            order = sorted(groups, key=lambda signature: -sum(tag_bits[tag] for tag in signature))
            cumulative = rng.randrange(population)
            for signature in order:
                following = cumulative + target * groups[signature]
                result[difficulty, signature] = following // population - cumulative // population
                cumulative = following
        return result

    def sample(self, limit, seed=None, with_position=False):
        """Uniform random sampling without replacement inside each allocated leaf.

        Sequential selection uses remaining quota / remaining population, keeping
        memory proportional to strata, not to source size or the export limit.
        Always finish the scan so late malformed input cannot publish a partial DB.
        """
        if file_stamp(self.source) != self.stamp:
            raise ValueError("Puzzle source changed since sampling census")
        rng = random.Random(seed)
        remaining = self.counts.copy()
        needed = self.quotas(limit, rng)
        candidates = (selected_rows(self.source, self.min_popularity, self.max_rd, with_position=True)
                      if with_position else selected_rows(self.source, self.min_popularity, self.max_rd))
        for candidate in candidates:
            fields, popularity = candidate[:2]
            key = stratum(fields)
            population, quota = remaining[key], needed.get(key, 0)
            if population <= 0:
                raise ValueError("Puzzle source changed since sampling census")
            remaining[key] -= 1
            if quota and (quota == population or rng.randrange(population) < quota):
                needed[key] -= 1
                yield candidate
        if any(remaining.values()) or any(needed.values()) or file_stamp(self.source) != self.stamp:
            raise ValueError("Puzzle source changed during sampling")

    def nested_sample(self, limits, seed=None):
        """Yield (first included size index, fields, popularity) in one source scan.

        Allocate from largest to smallest, treating each parent sample's stratum
        counts as the next population. Per-row categorical selection assigns the
        difference between adjacent quotas, guaranteeing containment without an
        in-memory set of sampled IDs.
        """
        if not limits or list(limits) != sorted(set(limits)) or limits[0] < 1:
            raise ValueError("Nested sample limits must be positive, distinct, and sorted")
        if file_stamp(self.source) != self.stamp:
            raise ValueError("Puzzle source changed since sampling census")
        yield from self.nested_sample_rows(limits, selected_rows(self.source, self.min_popularity, self.max_rd), seed)
        if file_stamp(self.source) != self.stamp:
            raise ValueError("Puzzle source changed during sampling")

    def nested_sample_rows(self, limits, rows, seed=None):
        """Allocate nested samples over a preselected pool, allowing clamped sizes."""
        if not limits or list(limits) != sorted(limits) or limits[0] < 1:
            raise ValueError("Nested sample limits must be positive and sorted")
        rng = random.Random(seed)
        populations = self.counts
        quotas = []
        for limit in reversed(limits):
            tags = Counter()
            for (_, signature), count in populations.items():
                tags.update({tag: count for tag in signature})
            parent = SamplingPlan(self.source, self.min_popularity, self.stamp,
                                  populations, tags, self.max_rd)
            allocation = parent.quotas(limit, rng)
            quotas.append(allocation)
            populations = Counter({key: count for key, count in allocation.items() if count})
        quotas.reverse()
        remaining = self.counts.copy()
        for fields, popularity in rows:
            key = stratum(fields)
            population = remaining[key]
            if population <= 0:
                raise ValueError("Puzzle source changed since sampling census")
            remaining[key] -= 1
            largest = quotas[-1].get(key, 0)
            if not largest:
                continue
            draw = rng.randrange(population)
            if draw >= largest:
                continue
            first = next(index for index, quota in enumerate(quotas) if draw < quota.get(key, 0))
            for quota in quotas[first:]:
                quota[key] -= 1
            yield first, fields, popularity
        if any(remaining.values()) or any(any(quota.values()) for quota in quotas):
            raise ValueError("Puzzle source changed during sampling")


@dataclass
class EnrichedPool:
    path: Path
    counts: Counter
    tags: Counter
    normal_count: int
    normal_bins: Counter
    supplemental_ids: set
    supplemental: dict

    @property
    def count(self):
        return sum(self.counts.values())

    def rows(self):
        with closing(sqlite3.connect(self.path)) as db:
            for row in db.execute("SELECT id,fen,moves,rating,themes,popularity FROM selected ORDER BY position"):
                yield list(row[:5]), row[5]


def enrich_selection(source, path, normal_rows, min_popularity, seed, stamp):
    """Stage normal selection unchanged, then reservoir-sample new upper-band IDs.

    IDs live on disk; only the at-most-2,000 supplemental records live in memory.
    Source positions keep the merged output in original CSV order across filters.
    """
    counts, tags, normal_bins = Counter(), Counter(), Counter()
    normal_count = 0
    reservoirs = [[] for _ in SUPPLEMENTAL_BANDS]
    available = [0 for _ in SUPPLEMENTAL_BANDS]
    rng = random.Random(None if seed is None else f"{seed}:upper-band-supplement")
    with closing(sqlite3.connect(path)) as db, db:
        db.executescript("CREATE TABLE selected(position INTEGER PRIMARY KEY,id TEXT UNIQUE,fen TEXT,moves TEXT,"
                         "rating TEXT,themes TEXT,popularity INTEGER); "
                         "CREATE TABLE supplemental_seen(id TEXT PRIMARY KEY) WITHOUT ROWID;")
        def insert(fields, popularity, position):
            db.execute("INSERT INTO selected VALUES(?,?,?,?,?,?,?)", (position, *fields, popularity))
            key = stratum(fields)
            counts[key] += 1
            tags.update(key[1])

        if file_stamp(source) != stamp:
            raise ValueError("Puzzle source changed before enrichment")
        for fields, popularity, position in normal_rows:
            insert(fields, popularity, position)
            normal_bins[int(fields[3]) // DIFFICULTY_BIN_WIDTH] += 1
            normal_count += 1
        if not normal_count:
            raise ValueError("No matching puzzles")
        if file_stamp(source) != stamp:
            raise ValueError("Puzzle source changed during normal selection")
        for fields, popularity, position in selected_rows(source, min_popularity, SUPPLEMENTAL_MAX_RD, with_position=True):
            rating = int(fields[3])
            band = next((i for i, (low, high) in enumerate(SUPPLEMENTAL_BANDS) if low <= rating < high), None)
            if band is None:
                continue
            existing = db.execute("SELECT position FROM selected WHERE id=?", (fields[0],)).fetchone()
            if existing is not None:
                if existing[0] != position:
                    raise sqlite3.IntegrityError("Duplicate puzzle ID in supplemental source")
                continue
            # Reject repeated candidates rather than biasing the reservoir by ID.
            db.execute("INSERT INTO supplemental_seen VALUES(?)", (fields[0],))
            available[band] += 1
            candidate = (fields, popularity, position)
            if len(reservoirs[band]) < SUPPLEMENTAL_PER_BAND:
                reservoirs[band].append(candidate)
            else:
                slot = rng.randrange(available[band])
                if slot < SUPPLEMENTAL_PER_BAND:
                    reservoirs[band][slot] = candidate
        if file_stamp(source) != stamp:
            raise ValueError("Puzzle source changed during supplemental selection")
        additions = sorted((row for group in reservoirs for row in group), key=lambda row: row[2])
        for fields, popularity, position in additions:
            insert(fields, popularity, position)
    supplemental = {"max_rd": SUPPLEMENTAL_MAX_RD, "per_band_limit": SUPPLEMENTAL_PER_BAND,
                    "bands": [{"minimum_rating": low, "maximum_rating": high - 1,
                               "available_additional": available[i], "added": len(reservoirs[i]),
                               "shortfall": max(0, SUPPLEMENTAL_PER_BAND - len(reservoirs[i]))}
                              for i, (low, high) in enumerate(SUPPLEMENTAL_BANDS)]}
    return EnrichedPool(Path(path), counts, tags, normal_count, normal_bins,
                        {row[0][0] for row in additions}, supplemental)


def export_paths(output, limits):
    """Single exports keep their filename; families use {size} or append -N."""
    output = Path(output)
    paths = []
    for limit in limits:
        if "{size}" in str(output):
            path = Path(str(output).replace("{size}", str(limit)))
        elif len(limits) > 1:
            path = output.with_name(f"{output.stem}-{limit}{output.suffix}")
        else:
            path = output
        paths.append(path)
    return paths


def process_multiple(source, limits, output, min_popularity=None, stats=False, seed=None,
                     max_rd=DEFAULT_MAX_RD):
    """Enrich the largest normal sample, then build exact-size nested children.

    Each file is published atomically, not the family as one filesystem operation.
    Input, sampling, and database errors occur before any destination is replaced.
    """
    source = Path(source)
    limits = sorted(set(limits))
    if not limits or limits[0] < 1:
        raise ValueError("Export limits must be positive")
    paths = export_paths(output, limits)
    resolved = [path.resolve() for path in paths]
    if source.resolve() in resolved or len(set(resolved)) != len(resolved):
        raise ValueError("Input and export destinations must all differ")
    plan = SamplingPlan.census(source, min_popularity, max_rd)
    available = sum(plan.counts.values())
    if not available:
        raise ValueError("No matching puzzles")
    paths[0].parent.mkdir(parents=True, exist_ok=True)
    reports = []
    with tempfile.TemporaryDirectory(prefix=".puzzle-family-", dir=paths[0].parent) as folder:
        pool = enrich_selection(source, Path(folder) / "pool.sqlite3",
                                plan.sample(limits[-1], seed, with_position=True), min_popularity, seed, plan.stamp)
        enriched_plan = SamplingPlan(source, min_popularity, plan.stamp, pool.counts, pool.tags, max_rd)
        effective_limits = [min(limit, pool.count) for limit in limits[:-1]] + [pool.count]
        staged = Path(folder) / "selected.csv"
        with staged.open("w", encoding="utf-8", newline="") as stream:
            writer = csv.writer(stream)
            for first, fields, popularity in enriched_plan.nested_sample_rows(effective_limits, pool.rows(), seed):
                writer.writerow([first, popularity] + fields)
        for index, (limit, path) in enumerate(zip(limits, paths)):
            supplemental_count = 0
            tags = Counter()
            popularity_distribution = Distribution(-100, 100, 10)
            difficulty_distribution = Distribution(0, 4000, DIFFICULTY_BIN_WIDTH)

            def rows():
                nonlocal supplemental_count
                with staged.open(encoding="utf-8", newline="") as stream:
                    for row in csv.reader(stream):
                        if int(row[0]) <= index:
                            fields, popularity = row[2:], int(row[1])
                            supplemental_count += fields[0] in pool.supplemental_ids
                            if stats:
                                tags.update(set(fields[4].split()))
                                popularity_distribution.add(popularity)
                                difficulty_distribution.add(int(fields[3]))
                            yield fields

            count = write_database(rows(), Path(folder) / f"{index}.sqlite3")
            if count != effective_limits[index]:
                raise ValueError("Incorrect nested sample size")
            report = {"output": str(path), "puzzles": count, "available_puzzles": available,
                      "min_popularity": min_popularity, "max_rd": max_rd, "limit": limit, "seed": seed,
                      "normal_puzzles": count - supplemental_count, "supplemental_puzzles": supplemental_count}
            if stats:
                report.update({"tags": dict(sorted(tags.items())),
                               "popularity": popularity_distribution.report(),
                               "difficulty": difficulty_distribution.report()})
            reports.append(report)
        if file_stamp(source) != plan.stamp:
            raise ValueError("Puzzle source changed before publishing exports")
        for index, path in enumerate(paths):
            path.parent.mkdir(parents=True, exist_ok=True)
            (Path(folder) / f"{index}.sqlite3").replace(path)
    return {"available_puzzles": available, "max_rd": max_rd, "exports": reports,
            "normal_largest_puzzles": pool.normal_count, "enriched_puzzles": pool.count,
            "normal_difficulty_counts": dict(sorted(pool.normal_bins.items())), "supplemental": pool.supplemental}


def parse_limits(text):
    try:
        limits = [int(value) for value in text.split(",")]
        if not limits or min(limits) < 1:
            raise ValueError()
        return sorted(set(limits))
    except ValueError:
        raise argparse.ArgumentTypeError("expected positive export sizes, e.g. 10000,50000,100000")


def process(source, min_popularity=None, output=None, stats=False, limit=None, seed=None,
            sampling_plan=None, max_rd=DEFAULT_MAX_RD):
    """Inspect normal filters, or export their selection plus upper-band additions."""
    source = Path(source)
    if output is not None and source.resolve() == Path(output).resolve():
        raise ValueError("Input and output must differ")
    if limit is not None and (limit < 1 or output is None):
        raise ValueError("A positive --limit requires --export")
    if seed is not None and limit is None:
        raise ValueError("--seed requires --limit")
    if sampling_plan is not None and (limit is None or sampling_plan.source.resolve() != source.resolve()
                                      or sampling_plan.min_popularity != min_popularity
                                      or sampling_plan.max_rd != max_rd):
        raise ValueError("Sampling plan does not match source, filter, or limit")
    plan = None
    if limit is not None:
        plan = sampling_plan if sampling_plan is not None else SamplingPlan.census(source, min_popularity, max_rd)
    tags = Counter()
    popularity_distribution = Distribution(-100, 100, 10)
    difficulty_distribution = Distribution(0, 4000, DIFFICULTY_BIN_WIDTH)
    count = 0

    def rows(selected):
        nonlocal count
        for fields, popularity in selected:
            count += 1
            if stats:
                tags.update(set(fields[4].split()))
                popularity_distribution.add(popularity)
                difficulty_distribution.add(int(fields[3]))
            yield fields

    pool = None
    if output is not None:
        output = Path(output)
        output.parent.mkdir(parents=True, exist_ok=True)
        stamp = plan.stamp if plan is not None else file_stamp(source)
        with tempfile.TemporaryDirectory(prefix=".puzzle-export-", dir=output.parent) as folder:
            normal = (plan.sample(limit, seed, with_position=True) if plan is not None else
                      selected_rows(source, min_popularity, max_rd, with_position=True))
            pool = enrich_selection(source, Path(folder) / "pool.sqlite3", normal, min_popularity, seed, stamp)
            temporary = Path(folder) / "catalog.sqlite3"
            write_database(rows(pool.rows()), temporary)
            if file_stamp(source) != stamp:
                raise ValueError("Puzzle source changed before publishing export")
            temporary.replace(output)
    else:
        for _ in rows(selected_rows(source, min_popularity, max_rd)):
            pass
    report = {"puzzles": count, "min_popularity": min_popularity, "max_rd": max_rd}
    if pool is not None:
        report.update({"normal_puzzles": pool.normal_count, "supplemental_puzzles": len(pool.supplemental_ids),
                       "enriched_puzzles": pool.count, "supplemental": pool.supplemental,
                       "normal_difficulty_counts": dict(sorted(pool.normal_bins.items()))})
    if plan is not None:
        report.update({"available_puzzles": sum(plan.counts.values()), "limit": limit, "seed": seed})
    if stats:
        report.update({
            "tags": dict(sorted(tags.items())),
            "popularity": popularity_distribution.report(),
            "difficulty": difficulty_distribution.report(),
        })
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=DEFAULT_SOURCE,
                        help="local CSV/.csv.zst; also the download destination (default: %(default)s)")
    parser.add_argument("--download", action="store_true", help="check upstream and download only if changed")
    parser.add_argument("--min-popularity", type=int, metavar="-100..100",
                        help="inclusive popularity threshold for statistics/export; omitted = no popularity cutoff")
    parser.add_argument("--max-rd", "--max_rd", type=int, default=DEFAULT_MAX_RD, metavar="N",
                        help="normal maximum RatingDeviation (default: %(default)s); export supplements use RD <=82")
    parser.add_argument("--stats", action="store_true", help="print JSON tag counts and numeric distributions")
    parser.add_argument("--export", type=Path, metavar="DB",
                        help="SQLite output; multiple sizes append -N, or replace {size} in this path")
    parser.add_argument("--limit", "--sizes", type=parse_limits, metavar="N[,N...]",
                        help="normal stratified sizes; largest gets up to 2,000 additions, smaller sizes stay exact")
    parser.add_argument("--seed", type=int, help="reproducible sampling seed (requires --limit)")
    args = parser.parse_args(argv)
    if not (args.download or args.stats or args.export is not None):
        parser.error("request --download, --stats, and/or --export DB")
    if args.min_popularity is not None and not -100 <= args.min_popularity <= 100:
        parser.error("--min-popularity must be between -100 and 100")
    if args.max_rd < 0:
        parser.error("--max-rd must be non-negative")
    if args.export is not None:
        destinations = export_paths(args.export, args.limit or [None])
        resolved = [path.resolve() for path in destinations]
        if args.source.resolve() in resolved or len(set(resolved)) != len(resolved):
            parser.error("input and output destinations must differ")
        if args.limit is None and "{size}" in str(args.export):
            parser.error("{size} in --export requires --limit")
    if args.download and args.source.suffix != ".zst":
        parser.error("--download requires a .zst source destination")
    if args.limit is not None and args.export is None:
        parser.error("a positive --limit requires --export")
    if args.seed is not None and args.limit is None:
        parser.error("--seed requires --limit")
    try:
        if args.download:
            changed = download_latest(args.source)
            print(f"{'Downloaded' if changed else 'Unchanged'}: {args.source}", file=sys.stderr)
        if args.stats or args.export is not None:
            if not args.source.exists():
                hint = ("Run with --download first (or combine --download --stats), "
                        "or use --source to select an existing CSV/.csv.zst.")
                raise ValueError(f"Puzzle source not found: {args.source}. {hint}")
            if args.limit is not None and len(args.limit) > 1:
                report = process_multiple(args.source, args.limit, args.export,
                                          args.min_popularity, args.stats, args.seed, max_rd=args.max_rd)
                exports = report["exports"]
            else:
                limit = args.limit[0] if args.limit is not None else None
                output = destinations[0] if args.export is not None else None
                report = process(args.source, args.min_popularity, output, args.stats,
                                 limit, args.seed, max_rd=args.max_rd)
                exports = [{**report, "output": str(output)}] if output is not None else []
            if args.stats:
                print(json.dumps(report, indent=2, sort_keys=True))
            for exported in exports:
                print(f"Wrote {exported['puzzles']} puzzles to {exported['output']}", file=sys.stderr)
            if exports:
                for band in report["supplemental"]["bands"]:
                    print(f"Upper band {band['minimum_rating']}-{band['maximum_rating']}: "
                          f"added {band['added']}/{SUPPLEMENTAL_PER_BAND} new puzzles "
                          f"(RD <={SUPPLEMENTAL_MAX_RD}, {band['available_additional']} eligible additional)",
                          file=sys.stderr)
    except (OSError, ValueError, sqlite3.Error, URLError, HTTPException) as error:
        parser.exit(1, f"error: {error}\n")


if __name__ == "__main__":
    main()
