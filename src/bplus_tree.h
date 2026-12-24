#ifndef BPLUS_TREE_H
#define BPLUS_TREE_H

#include "pager.h"
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

constexpr uint32_t DB_MAGIC = 0x42505444; // "BPTD"
constexpr uint32_t MAX_LEAF_KEYS = 8;
constexpr uint32_t MAX_INTERNAL_KEYS = 8;
constexpr uint32_t VALUE_SIZE = 64;

struct HeaderPage {
    uint32_t magic;
    uint32_t root_page_id;
    uint32_t page_count;
    uint32_t entry_count;
};

struct LeafPage {
    uint8_t is_leaf;
    uint8_t reserved[3];
    uint32_t key_count;
    uint32_t next_leaf;
    int64_t keys[MAX_LEAF_KEYS];
    char values[MAX_LEAF_KEYS][VALUE_SIZE];
};

struct InternalPage {
    uint8_t is_leaf;
    uint8_t reserved[3];
    uint32_t key_count;
    int64_t keys[MAX_INTERNAL_KEYS];
    uint32_t children[MAX_INTERNAL_KEYS + 1];
};

static_assert(sizeof(HeaderPage) <= PAGE_SIZE, "HeaderPage exceeds PAGE_SIZE");
static_assert(sizeof(LeafPage) <= PAGE_SIZE, "LeafPage exceeds PAGE_SIZE");
static_assert(sizeof(InternalPage) <= PAGE_SIZE, "InternalPage exceeds PAGE_SIZE");

class BPlusTree {
public:
    explicit BPlusTree(const std::string &db_file, size_t buffer_pool_pages = 32);

    bool insert(int64_t key, const std::string &value);
    bool search(int64_t key, std::string &out_value);
    bool remove(int64_t key);
    std::vector<std::pair<int64_t, std::string>> range_scan(int64_t low, int64_t high);
    void flush();

    uint32_t entry_count() const { return header_.entry_count; }
    uint32_t page_count() const { return pager_.num_pages(); }
    uint32_t root_page_id() const { return header_.root_page_id; }
    PagerStats buffer_stats() const { return pager_.stats(); }

private:
    struct SplitResult {
        bool did_split = false;
        int64_t promoted_key = 0;
        uint32_t right_page_id = 0;
    };

    void save_header();
    uint32_t find_leaf(int64_t key);
    void insert_recursive(uint32_t page_id, int64_t key, const char val[VALUE_SIZE],
                          bool &inserted_new, SplitResult &split);

    Pager pager_;
    HeaderPage header_{};
};

#endif
