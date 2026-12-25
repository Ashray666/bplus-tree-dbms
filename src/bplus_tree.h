// The B+ tree. Records are only in the leaves, in order, and each leaf knows the next one. The branches above them
// say which way to go.
#ifndef BPLUS_TREE_H
#define BPLUS_TREE_H

#include "pager.h"
#include <functional>
#include <string>
#include <utility>
#include <vector>

class BPlusTree {
public:
    /** `buffer_pool_pages` is how many pages may stay in memory. */
    explicit BPlusTree(const std::string &db_file, size_t buffer_pool_pages = 256);
    BPlusTree(Disk &disk, const std::string &db_file, size_t buffer_pool_pages = 256);
    ~BPlusTree();
    BPlusTree(const BPlusTree &) = delete;
    BPlusTree &operator=(const BPlusTree &) = delete;

    /** Adds a record, or replaces its value. Says whether it's new. The value can be any 0 to 1000 bytes. */
    bool insert(int64_t key, std::string_view value);
    bool search(int64_t key, std::string &out_value);
    bool remove(int64_t key);
    std::vector<std::pair<int64_t, std::string>> range_scan(int64_t low, int64_t high);
    /** The same, one record at a time, until `visit` says no. */
    void scan(int64_t low, int64_t high, const std::function<bool(int64_t, std::string_view)> &visit);

    /** Outside a transaction, every change is safe on the disk when it returns. Inside, that's when commit returns. */
    void begin();
    void commit();
    void rollback();
    bool in_transaction() const { return in_transaction_; }

    /** Moves everything from the log into the database file. */
    void flush();

    /** Reads the whole tree and checks that everything fits together. Throws if it doesn't. */
    void check();

    uint64_t entry_count() const { return pager_.meta.entries; }
    uint32_t page_count() const { return pager_.meta.pages; }
    uint32_t unused_pages() const { return pager_.meta.unused; }
    uint32_t root_page_id() const { return pager_.meta.root; }
    uint32_t height() const { return pager_.meta.height; }
    const PagerStats &buffer_stats() const { return pager_.stats(); }
    Pager &pager() { return pager_; }

private:
    struct Step { // one level on the way down: a branch, and which child was taken
        uint32_t page;
        uint32_t child;
    };

    Pager::Ref descend(int64_t key, std::vector<Step> *path = nullptr);
    void insert_cell(Pager::Ref page, uint32_t i, int64_t key, std::string_view value, std::vector<Step> &path);
    void merge_if_small(uint32_t page_id, std::vector<Step> &path);
    void change(const std::function<void()> &what);

    Pager pager_;
    bool in_transaction_ = false;
};

#endif
