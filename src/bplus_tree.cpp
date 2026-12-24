#include "bplus_tree.h"
#include <cstring>
#include <stdexcept>

namespace {

template <typename T>
T decode_page(const Page &p) {
    T obj{};
    std::memcpy(&obj, p.data, sizeof(T));
    return obj;
}

template <typename T>
Page encode_page(const T &obj) {
    Page p{};
    std::memset(p.data, 0, PAGE_SIZE);
    std::memcpy(p.data, &obj, sizeof(T));
    return p;
}

} // namespace

BPlusTree::BPlusTree(const std::string &db_file, size_t buffer_pool_pages)
    : pager_(db_file, buffer_pool_pages) {
    if (pager_.num_pages() == 0) {
        uint32_t header_id = pager_.allocate_page(); // Page 0
        uint32_t root_id = pager_.allocate_page();   // Page 1

        LeafPage root{};
        root.is_leaf = 1;
        root.key_count = 0;
        root.next_leaf = 0;
        pager_.write_page(root_id, encode_page(root));

        header_.magic = DB_MAGIC;
        header_.root_page_id = root_id;
        header_.page_count = pager_.num_pages();
        header_.entry_count = 0;
        pager_.write_page(header_id, encode_page(header_));
        pager_.flush_all();
    } else {
        Page raw{};
        if (!pager_.read_page(0, raw)) {
            throw std::runtime_error("Failed to read database header page.");
        }
        header_ = decode_page<HeaderPage>(raw);
        if (header_.magic != DB_MAGIC) {
            throw std::runtime_error("Invalid database file format (bad magic number).");
        }
    }
}

void BPlusTree::save_header() {
    header_.page_count = pager_.num_pages();
    pager_.write_page(0, encode_page(header_));
}

uint32_t BPlusTree::find_leaf(int64_t key) {
    uint32_t curr_id = header_.root_page_id;
    while (true) {
        Page raw{};
        if (!pager_.read_page(curr_id, raw)) {
            throw std::runtime_error("Corrupted page reference during traversal.");
        }
        if (raw.data[0] == 1) {
            return curr_id;
        }
        InternalPage node = decode_page<InternalPage>(raw);
        uint32_t idx = 0;
        while (idx < node.key_count && key >= node.keys[idx]) {
            idx++;
        }
        curr_id = node.children[idx];
    }
}

bool BPlusTree::search(int64_t key, std::string &out_value) {
    uint32_t leaf_id = find_leaf(key);
    Page raw{};
    if (!pager_.read_page(leaf_id, raw)) return false;
    LeafPage leaf = decode_page<LeafPage>(raw);

    for (uint32_t i = 0; i < leaf.key_count; i++) {
        if (leaf.keys[i] == key) {
            out_value = std::string(leaf.values[i]);
            return true;
        }
    }
    return false;
}

std::vector<std::pair<int64_t, std::string>> BPlusTree::range_scan(int64_t low, int64_t high) {
    std::vector<std::pair<int64_t, std::string>> results;
    if (low > high) return results;

    uint32_t leaf_id = find_leaf(low);
    while (leaf_id != 0) {
        Page raw{};
        if (!pager_.read_page(leaf_id, raw)) break;
        LeafPage leaf = decode_page<LeafPage>(raw);

        for (uint32_t i = 0; i < leaf.key_count; i++) {
            if (leaf.keys[i] > high) {
                return results;
            }
            if (leaf.keys[i] >= low) {
                results.emplace_back(leaf.keys[i], std::string(leaf.values[i]));
            }
        }
        leaf_id = leaf.next_leaf;
    }
    return results;
}

bool BPlusTree::remove(int64_t key) {
    uint32_t leaf_id = find_leaf(key);
    Page raw{};
    if (!pager_.read_page(leaf_id, raw)) return false;
    LeafPage leaf = decode_page<LeafPage>(raw);

    for (uint32_t i = 0; i < leaf.key_count; i++) {
        if (leaf.keys[i] == key) {
            for (uint32_t j = i; j + 1 < leaf.key_count; j++) {
                leaf.keys[j] = leaf.keys[j + 1];
                std::memcpy(leaf.values[j], leaf.values[j + 1], VALUE_SIZE);
            }
            leaf.key_count--;
            pager_.write_page(leaf_id, encode_page(leaf));
            if (header_.entry_count > 0) {
                header_.entry_count--;
            }
            save_header();
            return true;
        }
    }
    return false;
}

void BPlusTree::insert_recursive(uint32_t page_id, int64_t key, const char val[VALUE_SIZE],
                                 bool &inserted_new, SplitResult &split) {
    Page raw{};
    if (!pager_.read_page(page_id, raw)) {
        throw std::runtime_error("Failed to read page during insert.");
    }

    if (raw.data[0] == 1) {
        LeafPage leaf = decode_page<LeafPage>(raw);

        // Update in-place if key already exists
        for (uint32_t i = 0; i < leaf.key_count; i++) {
            if (leaf.keys[i] == key) {
                std::memcpy(leaf.values[i], val, VALUE_SIZE);
                pager_.write_page(page_id, encode_page(leaf));
                inserted_new = false;
                split.did_split = false;
                return;
            }
        }

        inserted_new = true;
        uint32_t pos = 0;
        while (pos < leaf.key_count && leaf.keys[pos] < key) {
            pos++;
        }

        if (leaf.key_count < MAX_LEAF_KEYS) {
            for (uint32_t i = leaf.key_count; i > pos; i--) {
                leaf.keys[i] = leaf.keys[i - 1];
                std::memcpy(leaf.values[i], leaf.values[i - 1], VALUE_SIZE);
            }
            leaf.keys[pos] = key;
            std::memcpy(leaf.values[pos], val, VALUE_SIZE);
            leaf.key_count++;
            pager_.write_page(page_id, encode_page(leaf));
            split.did_split = false;
            return;
        }

        // Leaf is full: split across two pages and link next_leaf
        int64_t tmp_keys[MAX_LEAF_KEYS + 1];
        char tmp_vals[MAX_LEAF_KEYS + 1][VALUE_SIZE];

        for (uint32_t i = 0; i < pos; i++) {
            tmp_keys[i] = leaf.keys[i];
            std::memcpy(tmp_vals[i], leaf.values[i], VALUE_SIZE);
        }
        tmp_keys[pos] = key;
        std::memcpy(tmp_vals[pos], val, VALUE_SIZE);
        for (uint32_t i = pos; i < leaf.key_count; i++) {
            tmp_keys[i + 1] = leaf.keys[i];
            std::memcpy(tmp_vals[i + 1], leaf.values[i], VALUE_SIZE);
        }

        constexpr uint32_t total = MAX_LEAF_KEYS + 1;
        constexpr uint32_t mid = total / 2;

        uint32_t right_id = pager_.allocate_page();
        LeafPage right{};
        right.is_leaf = 1;
        right.next_leaf = leaf.next_leaf;
        leaf.next_leaf = right_id;

        leaf.key_count = mid;
        for (uint32_t i = 0; i < mid; i++) {
            leaf.keys[i] = tmp_keys[i];
            std::memcpy(leaf.values[i], tmp_vals[i], VALUE_SIZE);
        }

        right.key_count = total - mid;
        for (uint32_t i = mid; i < total; i++) {
            right.keys[i - mid] = tmp_keys[i];
            std::memcpy(right.values[i - mid], tmp_vals[i], VALUE_SIZE);
        }

        pager_.write_page(page_id, encode_page(leaf));
        pager_.write_page(right_id, encode_page(right));

        split.did_split = true;
        split.promoted_key = right.keys[0];
        split.right_page_id = right_id;
        return;
    }

    // Internal node traversal
    InternalPage node = decode_page<InternalPage>(raw);
    uint32_t idx = 0;
    while (idx < node.key_count && key >= node.keys[idx]) {
        idx++;
    }

    SplitResult child_split{};
    insert_recursive(node.children[idx], key, val, inserted_new, child_split);
    if (!child_split.did_split) {
        split.did_split = false;
        return;
    }

    if (node.key_count < MAX_INTERNAL_KEYS) {
        for (uint32_t i = node.key_count; i > idx; i--) {
            node.keys[i] = node.keys[i - 1];
            node.children[i + 1] = node.children[i];
        }
        node.keys[idx] = child_split.promoted_key;
        node.children[idx + 1] = child_split.right_page_id;
        node.key_count++;
        pager_.write_page(page_id, encode_page(node));
        split.did_split = false;
        return;
    }

    // Internal node is full: split and push up middle key
    int64_t tmp_keys[MAX_INTERNAL_KEYS + 1];
    uint32_t tmp_children[MAX_INTERNAL_KEYS + 2];

    for (uint32_t i = 0; i < idx; i++) {
        tmp_keys[i] = node.keys[i];
    }
    tmp_keys[idx] = child_split.promoted_key;
    for (uint32_t i = idx; i < node.key_count; i++) {
        tmp_keys[i + 1] = node.keys[i];
    }

    for (uint32_t i = 0; i <= idx; i++) {
        tmp_children[i] = node.children[i];
    }
    tmp_children[idx + 1] = child_split.right_page_id;
    for (uint32_t i = idx + 1; i <= node.key_count; i++) {
        tmp_children[i + 1] = node.children[i];
    }

    constexpr uint32_t total_keys = MAX_INTERNAL_KEYS + 1;
    constexpr uint32_t mid = total_keys / 2;
    int64_t up_key = tmp_keys[mid];

    uint32_t right_id = pager_.allocate_page();
    InternalPage right{};
    right.is_leaf = 0;

    node.key_count = mid;
    for (uint32_t i = 0; i < mid; i++) {
        node.keys[i] = tmp_keys[i];
        node.children[i] = tmp_children[i];
    }
    node.children[mid] = tmp_children[mid];

    right.key_count = total_keys - mid - 1;
    for (uint32_t i = mid + 1; i < total_keys; i++) {
        right.keys[i - mid - 1] = tmp_keys[i];
        right.children[i - mid - 1] = tmp_children[i];
    }
    right.children[right.key_count] = tmp_children[total_keys];

    pager_.write_page(page_id, encode_page(node));
    pager_.write_page(right_id, encode_page(right));

    split.did_split = true;
    split.promoted_key = up_key;
    split.right_page_id = right_id;
}

bool BPlusTree::insert(int64_t key, const std::string &value) {
    char fixed_val[VALUE_SIZE];
    std::memset(fixed_val, 0, VALUE_SIZE);
    std::strncpy(fixed_val, value.c_str(), VALUE_SIZE - 1);

    bool inserted_new = false;
    SplitResult split{};
    insert_recursive(header_.root_page_id, key, fixed_val, inserted_new, split);

    if (split.did_split) {
        uint32_t new_root_id = pager_.allocate_page();
        InternalPage new_root{};
        new_root.is_leaf = 0;
        new_root.key_count = 1;
        new_root.keys[0] = split.promoted_key;
        new_root.children[0] = header_.root_page_id;
        new_root.children[1] = split.right_page_id;
        pager_.write_page(new_root_id, encode_page(new_root));
        header_.root_page_id = new_root_id;
    }

    if (inserted_new) {
        header_.entry_count++;
    }
    save_header();
    return inserted_new;
}

void BPlusTree::flush() {
    save_header();
    pager_.flush_all();
}
