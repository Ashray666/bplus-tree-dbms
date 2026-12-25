// Runs the engine on disks in memory that lose their power, and compares it with a std::map that never fails.
//
//   ./tests               everything, in a few seconds
//   ./tests power 5000    more power cuts, at random moments
//   ./tests moments 500   more power cuts at every step of a short piece of work
//   ./tests random 200    more random work
#include "../src/bplus_tree.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <map>

using Records = std::map<int64_t, std::string>;

static int failures = 0;

static void expect(bool ok, const std::string &what) {
    if (ok) return;
    failures++;
    std::cout << "FAILED: " << what << "\n";
}

template <typename Action> static std::string error_of(Action action) {
    try {
        action();
    } catch (const DatabaseError &e) {
        return e.what();
    }
    return "";
}

static Records everything(BPlusTree &db) {
    Records all;
    db.scan(INT64_MIN, INT64_MAX, [&](int64_t key, std::string_view value) {
        all.emplace(key, value);
        return true;
    });
    return all;
}

static std::string text(std::mt19937 &random, size_t longest) {
    std::string s(random() % (longest + 1), ' ');
    for (char &c : s) c = static_cast<char>(random()); // any byte at all
    return s;
}

/* ---------- One thing at a time ---------- */

static void test_checksum() {
    expect(crc32("123456789", 9) == 0xCBF43926, "the checksum is the standard CRC-32");
    expect(crc32("456789", 6, crc32("123", 3)) == 0xCBF43926, "and can be worked out in parts");
}

static void test_basics() {
    MemoryDisk disk;
    BPlusTree db(disk, "db");
    std::string value;
    expect(!db.search(1, value) && !db.remove(1) && db.range_scan(0, 9).empty(), "an empty database has nothing in it");
    expect(db.insert(2, "two") && db.insert(-3, "minus three") && !db.insert(2, "deux"), "insert says whether the key is new");
    expect(db.search(2, value) && value == "deux", "the newer value wins");
    expect(db.insert(INT64_MAX, "") && db.insert(INT64_MIN, std::string("\0b", 2)), "the largest and smallest key");
    expect(db.search(INT64_MIN, value) && value == std::string("\0b", 2), "a value can have a zero byte in it");
    expect(everything(db).size() == 4 && db.range_scan(-3, 2).size() == 2 && db.range_scan(2, -3).empty(), "ranges include both ends");
    expect(db.insert(5, std::string(MAX_VALUE, 'x')), "the longest value");
    expect(error_of([&] { db.insert(5, std::string(MAX_VALUE + 1, 'x')); }) != "" && db.search(5, value) && value.size() == MAX_VALUE, "one byte more is refused, and changes nothing");
    db.check();
}

static void test_transactions() {
    MemoryDisk disk;
    BPlusTree db(disk, "db", 8); // so little memory that the transaction has to spill into the log
    for (int i = 0; i < 500; i++) db.insert(i, "before");
    const Records before = everything(db);
    db.begin();
    for (int i = 0; i < 3000; i++) db.insert(i * 7, "during " + std::to_string(i));
    for (int i = 0; i < 400; i++) db.remove(i);
    db.rollback();
    expect(everything(db) == before && db.entry_count() == 500, "a rollback undoes all of it");
    db.check();
    db.begin();
    for (int i = 1000; i < 3000; i++) db.insert(i, "kept");
    db.commit();
    expect(db.entry_count() == 2500, "a commit keeps all of it");
    db.check();
    expect(error_of([&] { db.commit(); }) != "" && error_of([&] { db.rollback(); }) != "", "there has to be a transaction to end");
}

static void test_space() {
    MemoryDisk disk;
    BPlusTree db(disk, "db");
    db.begin();
    for (int i = 0; i < 20000; i++) db.insert(i, "value " + std::to_string(i));
    db.commit();
    const uint32_t pages = db.page_count(), height = db.height();
    expect(height == 2 && pages < 150, "20,000 small records in order fill their pages");
    for (int i = 0; i < 20000; i++) db.remove(i);
    db.check();
    expect(db.height() == 1 && db.entry_count() == 0 && db.unused_pages() == pages - 2, "removing everything frees every page but the root");
    db.begin();
    for (int i = 0; i < 20000; i++) db.insert(i, "value " + std::to_string(i));
    db.commit();
    expect(db.page_count() == pages, "and those pages are used again");
    db.check();
}

static void test_files() {
    MemoryDisk disk;
    const std::string notes = "These are my notes, not a database";
    disk.files["notes"].now.assign(notes.begin(), notes.end());
    expect(error_of([&] { BPlusTree db(disk, "notes"); }).find("isn't a database") != std::string::npos, "it says when a file isn't a database");
    expect(std::string(disk.files["notes"].now.begin(), disk.files["notes"].now.end()) == notes, "and leaves that file as it was");

    { // closing moves everything out of the log
        BPlusTree db(disk, "db");
        for (int i = 0; i < 300; i++) db.insert(i, "some text " + std::to_string(i));
    }
    expect(disk.files["db"].now.size() > PAGE_BYTES && disk.files["db-log"].now.empty(), "after closing, the log is empty");

    // Turning over any one bit has to be noticed, or not matter
    std::mt19937 random(1);
    const auto good = disk.files["db"].now;
    int noticed = 0;
    for (int n = 0; n < 500; n++) {
        auto &bytes = disk.files["db"].now = good;
        bytes[random() % bytes.size()] ^= static_cast<uint8_t>(1u << random() % 8);
        noticed += error_of([&] {
                       BPlusTree db(disk, "db");
                       db.check();
                   }) != "";
    }
    expect(noticed == 500, "one wrong bit was noticed " + std::to_string(noticed) + " times out of 500");
}

#if !defined(__wasi__)
static void test_real_disk() {
    const std::string name = "test_real.db";
    std::remove(name.c_str());
    std::remove((name + "-log").c_str());
    {
        BPlusTree db(name);
        for (int i = 0; i < 100; i++) db.insert(i, "on disk " + std::to_string(i));
        expect(error_of([&] { BPlusTree second(name); }).find("another program") != std::string::npos, "nobody else can open it at the same time");
    }
    {
        BPlusTree db(name);
        std::string value;
        expect(db.entry_count() == 100 && db.search(42, value) && value == "on disk 42", "a real file can be closed and opened again");
        db.check();
    }
    std::remove(name.c_str());
    std::remove((name + "-log").c_str());
}
#endif

/* ---------- Random work, compared with a map ---------- */

static void one_change(std::mt19937 &random, BPlusTree &db, Records &truth, int64_t keys, size_t longest) {
    const int64_t key = static_cast<int64_t>(random() % static_cast<uint64_t>(keys)) - keys / 2;
    if (random() % 5 < 3) {
        const std::string value = text(random, longest);
        const bool is_new = truth.insert_or_assign(key, value).second;
        expect(db.insert(key, value) == is_new, "insert knows whether a key is new");
    } else {
        expect(db.remove(key) == (truth.erase(key) == 1), "remove knows whether a key was there");
    }
}

static void test_random(uint32_t rounds) {
    for (uint32_t seed = 0; seed < rounds && !failures; seed++) {
        std::mt19937 random(seed);
        MemoryDisk disk;
        Records truth, saved;
        auto db = std::make_unique<BPlusTree>(disk, "db", 8 + random() % 40);
        const int64_t keys = 1 << (3 + random() % 10);
        const size_t longest = random() % 3 ? random() % 60 : MAX_VALUE;
        for (int n = 0; n < 4000; n++) {
            switch (random() % 400) {
            case 0: // close it and open it again
                if (db->in_transaction()) truth = saved;
                db.reset();
                db = std::make_unique<BPlusTree>(disk, "db", 8 + random() % 40);
                break;
            case 1: case 2: case 3: case 4:
                if (!db->in_transaction()) {
                    saved = truth;
                    db->begin();
                } else if (random() % 2) {
                    db->commit();
                } else {
                    db->rollback();
                    truth = saved;
                }
                break;
            default: one_change(random, *db, truth, keys, longest);
            }
            if (n % 500 == 499) {
                db->check();
                expect(everything(*db) == truth, "seed " + std::to_string(seed) + ": it has what a map has");
                const int64_t low = static_cast<int64_t>(random() % static_cast<uint64_t>(keys)) - keys / 2, high = low + static_cast<int64_t>(random() % 50);
                const auto range = db->range_scan(low, high);
                expect(Records(range.begin(), range.end()) == Records(truth.lower_bound(low), truth.upper_bound(high)), "a range has what a map's range has");
            }
        }
    }
    std::cout << rounds << " runs of 4,000 random changes, compared with a map\n";
}

/* ---------- Power cuts ---------- */

/** Works until the power goes, then opens the database again. Whatever was confirmed has to be there, and nothing half done. */
static void test_power(uint32_t cuts) {
    uint32_t unfinished_kept = 0, during_recovery = 0;
    for (uint32_t seed = 0; seed < cuts && !failures; seed++) {
        std::mt19937 random(seed);
        MemoryDisk disk;
        Records truth, confirmed; // now, and as of the last change that was confirmed
        const int64_t keys = 1 << (2 + random() % 9);
        const size_t longest = random() % 3 ? 40 : MAX_VALUE, memory = 8 + random() % 30;
        const uint32_t flush_every = random() % 3 ? 50 : 3; // often enough for the power to go while the log is being emptied
        disk.cut_after(random() % (random() % 2 ? 200 : 6000));
        try {
            BPlusTree db(disk, "db", memory);
            while (true) {
                const uint32_t changes = random() % 8 ? 1 : 1 + random() % 60;
                if (changes > 1) db.begin();
                for (uint32_t n = 0; n < changes; n++) {
                    // The map goes first. If the power goes now, this may turn out to be saved, or not.
                    const int64_t key = static_cast<int64_t>(random() % static_cast<uint64_t>(keys));
                    if (random() % 3) {
                        const std::string value = text(random, longest);
                        truth[key] = value;
                        db.insert(key, value);
                    } else {
                        truth.erase(key);
                        db.remove(key);
                    }
                }
                if (changes > 1) db.commit();
                confirmed = truth;
                if (random() % flush_every == 0) db.flush();
            }
        } catch (const PowerCut &) {
        }
        disk.lose_power(random());
        // The power may go again while it's recovering
        while (random() % 3 == 0) {
            disk.cut_after(random() % 12);
            try {
                BPlusTree db(disk, "db", memory);
                db.flush();
            } catch (const PowerCut &) {
                during_recovery++;
            }
            disk.lose_power(random());
        }
        const std::string problem = error_of([&] {
            BPlusTree db(disk, "db", memory);
            db.check();
            const Records found = everything(db);
            expect(found == confirmed || found == truth, "seed " + std::to_string(seed) + ": after the power cut it has " + std::to_string(found.size()) + " records instead of " + std::to_string(confirmed.size()));
            unfinished_kept += found != confirmed;
            db.insert(1, "and it still works");
            db.check();
        });
        expect(problem == "", "seed " + std::to_string(seed) + ": after the power cut: " + problem);
    }
    std::cout << cuts << " power cuts, and " << during_recovery << " more during recovery. In " << unfinished_kept << " of them the last change was saved, though nobody had been told yet\n";
}

/** The same short piece of work every time, with the power going at every single step of it, in many different ways. */
static void test_every_moment(uint32_t ways) {
    uint32_t cuts = 0;
    for (uint32_t step = 0, finished = 0; !finished && !failures; step++) {
        for (uint32_t way = 0; way < ways && !failures; way++, cuts++) {
            MemoryDisk disk;
            Records truth, confirmed;
            disk.cut_after(step);
            try {
                BPlusTree db(disk, "db", 8);
                for (int n = 0; n < 12; n++) {
                    const std::string value(700, static_cast<char>('a' + n));
                    // One small change, then one that touches many pages, right after the log was emptied
                    truth[n % 3] = value;
                    db.insert(n % 3, value);
                    confirmed = truth;
                    if (n % 2) db.flush();
                    if (n % 4 == 0) { // more than fits in memory, and then undone: this leaves pages in the log that nobody finished
                        db.begin();
                        for (int64_t key = 0; key < 60; key++) db.insert(key, std::string(700, 'x'));
                        db.rollback();
                    }
                    db.begin();
                    for (int64_t key = 0; key < 24; key += 1 + n % 4) {
                        if ((key + n) % 5) truth[key] = value;
                        else truth.erase(key);
                    }
                    for (int64_t key = 0; key < 24; key += 1 + n % 4) {
                        if ((key + n) % 5) db.insert(key, value);
                        else db.remove(key);
                    }
                    db.commit();
                    confirmed = truth;
                    if (n % 3 == 0) db.flush();
                }
                finished = 1;
            } catch (const PowerCut &) {
            }
            disk.lose_power(way * 7919 + step);
            const std::string problem = error_of([&] {
                BPlusTree db(disk, "db", 8);
                db.check();
                const Records found = everything(db);
                expect(found == confirmed || found == truth, "power cut at step " + std::to_string(step) + ", way " + std::to_string(way) + ": the records are wrong");
            });
            expect(problem == "", "power cut at step " + std::to_string(step) + ", way " + std::to_string(way) + ": " + problem);
        }
    }
    std::cout << cuts << " power cuts, " << ways << " at every step of the same work\n";
}

int main(int argc, char **argv) {
    const std::string only = argc > 1 ? argv[1] : "";
    const uint32_t count = argc > 2 ? static_cast<uint32_t>(std::atoi(argv[2])) : 0;
    if (only.empty()) {
        test_checksum();
        test_basics();
        test_transactions();
        test_space();
        test_files();
#if !defined(__wasi__)
        test_real_disk();
#endif
    }
    if (only.empty() || only == "random") test_random(count ? count : 40);
    if (only.empty() || only == "moments") test_every_moment(count ? count : 60);
    if (only.empty() || only == "power") test_power(count ? count : 1000);
    std::cout << (failures ? "Some tests failed\n" : "Everything passed\n");
    return failures ? 1 : 0;
}
