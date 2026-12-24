#include "bplus_tree.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

struct FlatRecord {
    int64_t key;
    char value[VALUE_SIZE];
};

int main() {
    constexpr int64_t N = 100000;
    constexpr int Q = 1000;
    const std::string db_file = "bench_100k.db";
    const std::string flat_file = "bench_100k_flat.bin";
    std::remove(db_file.c_str());
    std::remove(flat_file.c_str());

    std::cout << "Loading " << N << " records into B+ Tree and unindexed flat file...\n";

    // 1. Build 100,000-record B+ Tree and matching flat binary file
    {
        BPlusTree db(db_file, 32000);
        std::ofstream flat(flat_file, std::ios::binary);
        for (int64_t i = 1; i <= N; i++) {
            int64_t key = (i * 7919LL) % N + 1;
            std::string val = "record_" + std::to_string(key);
            db.insert(key, val);

            FlatRecord rec{};
            rec.key = key;
            std::strncpy(rec.value, val.c_str(), VALUE_SIZE - 1);
            flat.write(reinterpret_cast<const char *>(&rec), sizeof(FlatRecord));
        }
        db.flush();
    }

    // Build 1,000 deterministic query keys spread across [1..100000]
    std::vector<int64_t> queries(Q);
    for (int i = 0; i < Q; i++) {
        queries[i] = ((static_cast<int64_t>(i + 1) * 9973LL) % N) + 1;
    }

    // 2. B+ Tree: 1,000 lookups WITH 1,024-page (4MB) LRU buffer pool
    double btree_buf_ms = 0.0;
    PagerStats stats_buf{};
    int ok_buf = 0;
    {
        BPlusTree db(db_file, 1024);
        std::string out;
        auto t0 = std::chrono::high_resolution_clock::now();
        for (int64_t k : queries) {
            if (db.search(k, out)) ok_buf++;
        }
        auto t1 = std::chrono::high_resolution_clock::now();
        btree_buf_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        stats_buf = db.buffer_stats();
    }

    // 3. B+ Tree: 1,000 lookups WITHOUT effective caching (minimal 4-page buffer)
    double btree_min_ms = 0.0;
    PagerStats stats_min{};
    int ok_min = 0;
    {
        BPlusTree db(db_file, 4);
        std::string out;
        auto t0 = std::chrono::high_resolution_clock::now();
        for (int64_t k : queries) {
            if (db.search(k, out)) ok_min++;
        }
        auto t1 = std::chrono::high_resolution_clock::now();
        btree_min_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        stats_min = db.buffer_stats();
    }

    // 4. Linear scan on the same 100,000-record flat file for the same 1,000 keys
    std::cout << "Running " << Q << " full linear scans on " << N << " records...\n";
    double linear_ms = 0.0;
    int ok_lin = 0;
    {
        std::ifstream flat(flat_file, std::ios::binary);
        std::vector<FlatRecord> chunk(1024);
        auto t0 = std::chrono::high_resolution_clock::now();
        for (int64_t k : queries) {
            flat.clear();
            flat.seekg(0, std::ios::beg);
            bool found = false;
            while (!found && flat) {
                flat.read(reinterpret_cast<char *>(chunk.data()),
                          static_cast<std::streamsize>(chunk.size() * sizeof(FlatRecord)));
                std::streamsize got = flat.gcount() / static_cast<std::streamsize>(sizeof(FlatRecord));
                for (std::streamsize i = 0; i < got; i++) {
                    if (chunk[i].key == k) {
                        found = true;
                        ok_lin++;
                        break;
                    }
                }
            }
        }
        auto t1 = std::chrono::high_resolution_clock::now();
        linear_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    }

    std::remove(db_file.c_str());
    std::remove(flat_file.c_str());

    double speedup = btree_buf_ms > 0.0 ? (linear_ms / btree_buf_ms) : 0.0;
    double read_drop = stats_min.disk_reads > 0
        ? (100.0 * (stats_min.disk_reads - stats_buf.disk_reads) / stats_min.disk_reads) : 0.0;

    std::cout << std::fixed << std::setprecision(2)
              << "\n=== DBMS 100,000-RECORD BENCHMARK (1,000 LOOKUPS) ===\n"
              << "B+ Tree (1024-page buffer): " << btree_buf_ms << " ms (" << ok_buf << "/" << Q
              << " found) | Disk reads: " << stats_buf.disk_reads
              << " | Cache hits: " << stats_buf.cache_hits << "\n"
              << "B+ Tree (4-page minimal):   " << btree_min_ms << " ms (" << ok_min << "/" << Q
              << " found) | Disk reads: " << stats_min.disk_reads << "\n"
              << "Linear scan (100k flat):    " << linear_ms << " ms (" << ok_lin << "/" << Q
              << " found)\n"
              << "Speedup vs linear scan:     " << speedup << "x faster\n"
              << "Disk read reduction:        " << read_drop << "% fewer disk reads with page buffer\n";
    return 0;
}
