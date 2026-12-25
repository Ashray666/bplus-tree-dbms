// Measures the engine on a real disk.
//
//   g++ -O2 -std=c++17 benchmarks/bench.cpp src/bplus_tree.cpp src/pager.cpp src/log.cpp src/page.cpp src/disk.cpp -o bench
//   ./bench            1,000,000 records
//   ./bench 100000     fewer
//
// With -DWITH_SQLITE and -lsqlite3 it does the same work in SQLite, on the same disk, with the same amount of memory.
#include "../src/bplus_tree.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <numeric>

#ifdef WITH_SQLITE
#include <sqlite3.h>
#endif

constexpr size_t MEMORY = 256; // pages, which is 1 MB
constexpr int LOOKUPS = 100000, SMALL_SAVES = 2000;

static double seconds(const std::function<void()> &work) {
    const auto start = std::chrono::steady_clock::now();
    work();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

static std::string value_of(int64_t key) { return "record number " + std::to_string(key); }

static void report(const char *what, double count, double time, const std::string &more = "") {
    std::printf("  %-34s %12.0f per second%s\n", what, count / time, more.c_str());
}

static double megabytes(const std::string &name) { return static_cast<double>(RealDisk().open(name)->size()) / 1e6; }

static void remove_files(const std::string &name) {
    for (const char *end : {"", "-log", "-wal", "-shm", "-journal"}) std::remove((name + end).c_str());
}

int main(int argc, char **argv) {
    const int64_t count = argc > 1 ? std::atoll(argv[1]) : 1000000;
    std::vector<int64_t> keys(static_cast<size_t>(count));
    std::iota(keys.begin(), keys.end(), 1);
    std::mt19937_64 random(1);
    std::shuffle(keys.begin(), keys.end(), random);
    std::vector<int64_t> wanted(LOOKUPS);
    for (auto &k : wanted) k = static_cast<int64_t>(random() % static_cast<uint64_t>(count)) + 1;

    const std::string file = "bench.db";
    remove_files(file);
    std::printf("%lld records in random order, 1 MB of memory\n\nThis engine\n", static_cast<long long>(count));
    {
        BPlusTree db(file, MEMORY);
        report("Adding, all in one transaction", static_cast<double>(count), seconds([&] {
                   db.begin();
                   for (const int64_t k : keys) db.insert(k, value_of(k));
                   db.commit();
                   db.flush();
               }));
        std::printf("  %-34s %12u levels, %u pages\n", "The tree", db.height(), db.page_count());
    }
    std::printf("  %-34s %12.1f MB\n", "The file", megabytes(file));
    {
        BPlusTree db(file, MEMORY);
        std::string value;
        int64_t found = 0;
        const double time = seconds([&] {
            for (const int64_t k : wanted) found += db.search(k, value) && value == value_of(k);
        });
        char more[80];
        std::snprintf(more, sizeof more, ", %.2f pages read from the disk each", static_cast<double>(db.buffer_stats().disk_reads) / LOOKUPS);
        report("Finding one at random", LOOKUPS, time, more);
        if (found != LOOKUPS) return std::puts("Some were missing"), 1;

        uint64_t bytes = 0;
        report("Reading all of them in order", static_cast<double>(count), seconds([&] {
                   db.scan(INT64_MIN, INT64_MAX, [&](int64_t, std::string_view v) { return bytes += v.size(), true; });
               }));
        report("Adding, each one safe on its own", SMALL_SAVES, seconds([&] {
                   for (int i = 1; i <= SMALL_SAVES; i++) db.insert(count + i, value_of(i));
               }));
        db.check();
    }
    remove_files(file);

#ifdef WITH_SQLITE
    std::printf("\nSQLite %s\n", sqlite3_libversion());
    sqlite3 *db;
    sqlite3_open(file.c_str(), &db);
    const auto run = [&](const char *sql) {
        if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) != SQLITE_OK) std::puts(sqlite3_errmsg(db)), std::exit(1);
    };
    run("PRAGMA page_size = 4096; PRAGMA journal_mode = WAL; PRAGMA synchronous = FULL; PRAGMA cache_size = 256; CREATE TABLE t (key INTEGER PRIMARY KEY, value TEXT)");
    sqlite3_stmt *add, *find, *all;
    sqlite3_prepare_v2(db, "INSERT INTO t VALUES (?, ?)", -1, &add, nullptr);
    sqlite3_prepare_v2(db, "SELECT value FROM t WHERE key = ?", -1, &find, nullptr);
    sqlite3_prepare_v2(db, "SELECT key, value FROM t ORDER BY key", -1, &all, nullptr);
    const auto insert = [&](int64_t k, const std::string &v) {
        sqlite3_bind_int64(add, 1, k);
        sqlite3_bind_text(add, 2, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT);
        if (sqlite3_step(add) != SQLITE_DONE) std::puts(sqlite3_errmsg(db)), std::exit(1);
        sqlite3_reset(add);
    };
    report("Adding, all in one transaction", static_cast<double>(count), seconds([&] {
               run("BEGIN");
               for (const int64_t k : keys) insert(k, value_of(k));
               run("COMMIT; PRAGMA wal_checkpoint(TRUNCATE)");
           }));
    std::printf("  %-34s %12.1f MB\n", "The file", megabytes(file));
    int64_t found = 0;
    report("Finding one at random", LOOKUPS, seconds([&] {
               for (const int64_t k : wanted) {
                   sqlite3_bind_int64(find, 1, k);
                   found += sqlite3_step(find) == SQLITE_ROW && value_of(k) == reinterpret_cast<const char *>(sqlite3_column_text(find, 0));
                   sqlite3_reset(find);
               }
           }));
    if (found != LOOKUPS) return std::puts("Some were missing"), 1;
    uint64_t bytes = 0;
    report("Reading all of them in order", static_cast<double>(count), seconds([&] {
               while (sqlite3_step(all) == SQLITE_ROW) bytes += static_cast<uint64_t>(sqlite3_column_bytes(all, 1));
               sqlite3_reset(all);
           }));
    report("Adding, each one safe on its own", SMALL_SAVES, seconds([&] {
               for (int i = 1; i <= SMALL_SAVES; i++) insert(count + i, value_of(i));
           }));
    for (sqlite3_stmt *s : {add, find, all}) sqlite3_finalize(s);
    sqlite3_close(db);
    remove_files(file);
#endif
    return 0;
}
