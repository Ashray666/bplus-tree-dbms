#include "bplus_tree.h"
#include <algorithm>
#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>

static int run_self_test() {
    const std::string test_file = "test_verify.db";
    std::remove(test_file.c_str());

    std::cout << "Running persistence & B+ Tree split verification...\n";

    // Phase 1: Insert 60 out-of-order keys (triggers leaf + internal splits & LRU evictions)
    {
        BPlusTree db(test_file, 8);
        for (int i = 1; i <= 60; i++) {
            int key = (i * 37) % 60 + 1;
            db.insert(key, "record_" + std::to_string(key));
        }
        db.insert(25, "updated_record_25");
        db.remove(40);
        db.flush();

        auto s = db.buffer_stats();
        std::cout << "  Phase 1 (Write): entries=" << db.entry_count()
                  << ", pages=" << db.page_count()
                  << ", root_page=" << db.root_page_id()
                  << ", hits=" << s.cache_hits
                  << ", evictions=" << s.evictions << "\n";
    }

    // Phase 2: Reopen from disk and validate every record + range scan
    {
        BPlusTree db(test_file, 8);
        if (db.entry_count() != 59) {
            std::cerr << "[FAIL] Expected 59 entries after reload, got " << db.entry_count() << "\n";
            return 1;
        }

        std::string val;
        for (int k = 1; k <= 60; k++) {
            bool found = db.search(k, val);
            if (k == 40) {
                if (found) {
                    std::cerr << "[FAIL] Deleted key 40 still present.\n";
                    return 1;
                }
            } else {
                std::string expected = (k == 25) ? "updated_record_25" : ("record_" + std::to_string(k));
                if (!found || val != expected) {
                    std::cerr << "[FAIL] Mismatch at key " << k << "\n";
                    return 1;
                }
            }
        }

        auto range = db.range_scan(10, 20);
        if (range.size() != 11 || range.front().first != 10 || range.back().first != 20) {
            std::cerr << "[FAIL] Range scan [10..20] returned wrong count: " << range.size() << "\n";
            return 1;
        }

        auto s = db.buffer_stats();
        std::cout << "  Phase 2 (Reload): verified 59 keys + range scan [10..20] "
                  << "(disk_reads=" << s.disk_reads << ", cache_hits=" << s.cache_hits << ")\n";
    }

    std::remove(test_file.c_str());
    std::cout << "[OK] All B+ Tree & disk persistence tests passed.\n";
    return 0;
}

static void print_help() {
    std::cout << "Commands:\n"
              << "  INSERT <int_key> <value>   Insert or update a record\n"
              << "  SELECT <int_key>           Point lookup by key\n"
              << "  RANGE <low> <high>         Ordered range scan across leaf pages\n"
              << "  DELETE <int_key>           Delete a record by key\n"
              << "  STATS                      Show tree metadata and LRU buffer stats\n"
              << "  FLUSH                      Flush dirty pages to disk\n"
              << "  EXIT                       Flush and quit\n";
}

int main(int argc, char **argv) {
    if (argc >= 2 && std::string(argv[1]) == "--test") {
        return run_self_test();
    }

    std::string db_path = (argc >= 2) ? argv[1] : "storage.db";
    BPlusTree db(db_path);

    std::cout << "B+ Tree DBMS opened '" << db_path << "' (" << db.entry_count()
              << " records, " << db.page_count() << " pages).\n";
    print_help();

    std::string line;
    while (true) {
        std::cout << "db> ";
        if (!std::getline(std::cin, line)) break;

        std::istringstream iss(line);
        std::string cmd;
        if (!(iss >> cmd)) continue;

        std::transform(cmd.begin(), cmd.end(), cmd.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });

        if (cmd == "EXIT" || cmd == "QUIT") {
            db.flush();
            break;
        } else if (cmd == "HELP") {
            print_help();
        } else if (cmd == "INSERT") {
            int64_t key = 0;
            if (!(iss >> key)) {
                std::cout << "Usage: INSERT <int_key> <value>\n";
                continue;
            }
            std::string val;
            std::getline(iss >> std::ws, val);
            bool is_new = db.insert(key, val);
            std::cout << (is_new ? "Inserted" : "Updated") << " key " << key << ".\n";
        } else if (cmd == "SELECT") {
            int64_t key = 0;
            if (!(iss >> key)) {
                std::cout << "Usage: SELECT <int_key>\n";
                continue;
            }
            std::string val;
            if (db.search(key, val)) {
                std::cout << key << " => " << val << "\n";
            } else {
                std::cout << "(not found)\n";
            }
        } else if (cmd == "RANGE") {
            int64_t low = 0, high = 0;
            if (!(iss >> low >> high)) {
                std::cout << "Usage: RANGE <low> <high>\n";
                continue;
            }
            auto rows = db.range_scan(low, high);
            for (const auto &row : rows) {
                std::cout << "  " << row.first << " => " << row.second << "\n";
            }
            std::cout << "(" << rows.size() << " rows)\n";
        } else if (cmd == "DELETE") {
            int64_t key = 0;
            if (!(iss >> key)) {
                std::cout << "Usage: DELETE <int_key>\n";
                continue;
            }
            std::cout << (db.remove(key) ? "Deleted.\n" : "Key not found.\n");
        } else if (cmd == "STATS") {
            auto s = db.buffer_stats();
            std::cout << "Entries: " << db.entry_count()
                      << " | Pages: " << db.page_count()
                      << " | Root Page: " << db.root_page_id() << "\n"
                      << "Buffer Pool -> Hits: " << s.cache_hits
                      << " | Misses: " << s.cache_misses
                      << " | Evictions: " << s.evictions
                      << " | Disk Reads: " << s.disk_reads
                      << " | Disk Writes: " << s.disk_writes << "\n";
        } else if (cmd == "FLUSH") {
            db.flush();
            std::cout << "Flushed dirty pages to disk.\n";
        } else {
            std::cout << "Unknown command. Type HELP for usage.\n";
        }
    }

    return 0;
}
