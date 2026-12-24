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
