# Disk-Backed B+ Tree Database Engine

A lightweight key-value database engine built from scratch in C++17 implementing a disk-persisted B+ Tree index over fixed-size 4KB pages with an in-memory LRU page buffer pool.

## Architecture
- **Page Storage & LRU Buffer Pool (`src/pager.h`, `src/pager.cpp`)**: Manages fixed 4096-byte pages on disk with an in-memory LRU cache, dirty-page write-back on eviction, and I/O telemetry (`cache_hits`, `cache_misses`, `evictions`, `disk_reads`, `disk_writes`).
- **B+ Tree Index (`src/bplus_tree.h`, `src/bplus_tree.cpp`)**: Stores metadata header, internal routing nodes, and linked leaf pages (`next_leaf`) directly in binary pages. Supports `O(log n)` inserts with recursive leaf/internal/root node splits, point lookups, ordered range scans, and in-place leaf deletion.
- **Interactive CLI & Persistence Test (`src/main.cpp`)**: Provides an interactive `INSERT`, `SELECT`, `RANGE`, `DELETE`, `STATS`, and `FLUSH` shell plus an automated `--test` suite that verifies multi-level splits and cold disk reloads.

## Build & Run
```bash
g++ -Wall -Wextra -std=c++17 src/main.cpp src/pager.cpp src/bplus_tree.cpp -o bplus_dbms
./bplus_dbms --test
./bplus_dbms storage.db
```

## Tech Stack
- C++17, GCC / MinGW, Binary File I/O

## Verified Benchmarks (100,000 Records, 1,000 Lookups)
Reproduce with:
```bash
g++ -O2 -std=c++17 -I src benchmarks/bench_100k.cpp src/bplus_tree.cpp src/pager.cpp -o bench_100k
./bench_100k
```

| Configuration | 1,000 Lookups | Disk Reads | Result |
| :--- | :---: | :---: | :--- |
| **B+ Tree (1,024-page LRU buffer)** | **21.81 ms** | **3,144** | **29.55x faster** than linear scan (4,857 cache hits) |
| **B+ Tree (4-page minimal buffer)** | 27.63 ms | 7,001 | **55.09% fewer disk reads** with buffer pool enabled |
| **Unindexed Linear Scan (100k flat file)** | 644.63 ms | ? | Baseline |
