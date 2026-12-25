#include "bplus_tree.h"

#include <set>

namespace {
RealDisk real_disk;
}

BPlusTree::BPlusTree(const std::string &db_file, size_t buffer_pool_pages) : BPlusTree(real_disk, db_file, buffer_pool_pages) {}

BPlusTree::BPlusTree(Disk &disk, const std::string &db_file, size_t buffer_pool_pages) : pager_(disk, db_file, buffer_pool_pages) {}

BPlusTree::~BPlusTree() {
    try {
        if (in_transaction_) rollback(); // it was never committed
        pager_.checkpoint();
    } catch (const std::exception &) {
        // Everything that was committed is in the log, and will be found there next time
    }
}

/* ---------- Transactions ---------- */

void BPlusTree::begin() {
    if (in_transaction_) throw DatabaseError("There's already a transaction");
    in_transaction_ = true;
}

void BPlusTree::commit() {
    if (!in_transaction_) throw DatabaseError("There's no transaction to commit");
    in_transaction_ = false;
    pager_.commit();
}

void BPlusTree::rollback() {
    if (!in_transaction_) throw DatabaseError("There's no transaction to roll back");
    in_transaction_ = false;
    pager_.rollback();
}

/** Makes one change. If anything goes wrong half way, it's as if it never started. */
void BPlusTree::change(const std::function<void()> &what) {
    try {
        what();
    } catch (...) {
        in_transaction_ = false;
        pager_.rollback();
        throw;
    }
    if (!in_transaction_) pager_.commit();
}

void BPlusTree::flush() {
    if (in_transaction_) throw DatabaseError("Commit or roll back the transaction first");
    pager_.checkpoint();
}

/* ---------- Reading ---------- */

/** Goes from the root to the leaf where this key belongs. */
Pager::Ref BPlusTree::descend(int64_t key, std::vector<Step> *path) {
    Pager::Ref page = pager_.get(pager_.meta.root);
    for (uint32_t depth = 1; page->head.type == BRANCH; depth++) {
        if (depth >= pager_.meta.height) throw DatabaseError("The tree is deeper than it says");
        const uint32_t child = page->child_for(key);
        if (path) path->push_back({page->head.id, child});
        page = pager_.get(page->child(child));
    }
    if (page->head.type != LEAF) throw DatabaseError("Page " + std::to_string(page->head.id) + " should be part of the tree");
    return page;
}

bool BPlusTree::search(int64_t key, std::string &out_value) {
    const Pager::Ref leaf = descend(key);
    const uint32_t i = leaf->find(key);
    if (i == leaf->head.count || leaf->key(i) != key) return false;
    out_value = leaf->value(i);
    return true;
}

void BPlusTree::scan(int64_t low, int64_t high, const std::function<bool(int64_t, std::string_view)> &visit) {
    if (low > high) return;
    Pager::Ref leaf = descend(low);
    for (uint32_t i = leaf->find(low);;) {
        if (i == leaf->head.count) {
            if (leaf->head.link == 0) return;
            leaf = pager_.get(leaf->head.link);
            i = 0;
        } else {
            if (leaf->key(i) > high || !visit(leaf->key(i), leaf->value(i))) return;
            i++;
        }
    }
}

std::vector<std::pair<int64_t, std::string>> BPlusTree::range_scan(int64_t low, int64_t high) {
    std::vector<std::pair<int64_t, std::string>> found;
    scan(low, high, [&](int64_t key, std::string_view value) {
        found.emplace_back(key, value);
        return true;
    });
    return found;
}

/* ---------- Adding ---------- */

bool BPlusTree::insert(int64_t key, std::string_view value) {
    if (value.size() > MAX_VALUE) throw DatabaseError("A value can't be longer than " + std::to_string(MAX_VALUE) + " bytes");
    bool is_new = true;
    change([&] {
        std::vector<Step> path;
        Pager::Ref leaf = descend(key, &path);
        const uint32_t i = leaf->find(key);
        if (i < leaf->head.count && leaf->key(i) == key) {
            is_new = false;
            leaf.edit().remove(i);
        } else {
            pager_.meta.entries++;
        }
        insert_cell(leaf, i, key, value, path);
    });
    return is_new;
}

/** Puts a cell into a page. A page that's full is split in two, and the page above gets a cell for the new half. */
void BPlusTree::insert_cell(Pager::Ref page, uint32_t i, int64_t key, std::string_view value, std::vector<Step> &path) {
    const uint32_t cost = Page::cost(value.size());
    if (page->room() >= cost) {
        page.edit().insert(i, key, value);
        return;
    }

    const bool is_leaf = page->head.type == LEAF;
    Pager::Ref right = pager_.allocate(static_cast<PageType>(page->head.type));
    Page &a = page.edit(), &b = right.edit();

    // All the cells in a row, with the new one among them. Where should the right half begin?
    const uint32_t count = page->head.count + 1u;
    const auto size = [&](uint32_t n) { return n == i ? cost : Page::cost(a.value(n < i ? n : n - 1).size()); };
    uint32_t split = 0;
    if (i == count - 1 && a.head.link == 0) {
        split = i; // Keys that arrive in order always go at the very end. Nothing more will go into the left half, so leave it full.
    } else {
        const uint32_t total = a.used() + cost;
        for (uint32_t left = 0; split < count - 1 && left + size(split) / 2 < total / 2; split++) left += size(split);
        if (split == 0) split = 1;
    }
    const uint32_t stay = i < split ? split - 1 : split;
    for (uint32_t n = stay; n < a.head.count; n++) b.insert(b.head.count, a.key(n), a.value(n));
    while (a.head.count > stay) a.remove(a.head.count - 1u);
    if (i < split) a.insert(i, key, value);
    else b.insert(i - split, key, value);

    int64_t first = b.key(0);
    if (is_leaf) {
        b.head.link = a.head.link;
        a.head.link = b.head.id;
    } else { // in a branch, the middle key moves up instead of being copied
        b.head.link = b.child(1);
        b.remove(0);
    }

    const uint32_t right_id = b.head.id;
    if (path.empty()) { // that was the root, so the tree grows one level, at the top
        Pager::Ref root = pager_.allocate(BRANCH);
        root.edit().head.link = a.head.id;
        root.edit().insert_child(0, first, right_id);
        pager_.meta.root = root->head.id;
        pager_.meta.height++;
        return;
    }
    const Step above = path.back();
    path.pop_back();
    insert_cell(pager_.get(above.page), above.child, first, {reinterpret_cast<const char *>(&right_id), sizeof right_id}, path);
}

/* ---------- Removing ---------- */

bool BPlusTree::remove(int64_t key) {
    bool found = false;
    change([&] {
        std::vector<Step> path;
        Pager::Ref leaf = descend(key, &path);
        const uint32_t i = leaf->find(key);
        if (i == leaf->head.count || leaf->key(i) != key) return;
        found = true;
        leaf.edit().remove(i);
        pager_.meta.entries--;
        merge_if_small(leaf->head.id, path);
    });
    return found;
}

/** When a page is less than half full and fits into its neighbour, the two become one, and the other is free again. */
void BPlusTree::merge_if_small(uint32_t page_id, std::vector<Step> &path) {
    while (!path.empty()) {
        const Pager::Ref page = pager_.get(page_id);
        if (page->used() >= Page::CAPACITY / 2) return;
        const Step above = path.back();
        path.pop_back();
        Pager::Ref parent = pager_.get(above.page);

        // Either neighbour will do. The one on the right always goes into the one on the left.
        bool merged = false;
        for (const uint32_t left : {above.child - 1, above.child}) {
            if (left >= parent->head.count) continue; // also when there's nothing on the left, since 0 - 1 is huge
            Pager::Ref a = pager_.get(parent->child(left));
            const Pager::Ref b = pager_.get(parent->child(left + 1));
            const bool is_leaf = a->head.type == LEAF;
            if (a->used() + b->used() + (is_leaf ? 0 : Page::cost(4)) > Page::CAPACITY) continue;

            Page &to = a.edit();
            if (is_leaf) to.head.link = b->head.link;
            else to.insert_child(to.head.count, parent->key(left), b->child(0)); // the key above comes back down
            for (uint32_t i = 0; i < b->head.count; i++) to.insert(to.head.count, b->key(i), b->value(i));
            parent.edit().remove(left);
            pager_.release(b->head.id);
            merged = true;
            break;
        }
        if (!merged) return;
        page_id = above.page;
    }

    // The root may have only one child left. Then that child is the root, and the tree is one level lower.
    const Pager::Ref root = pager_.get(pager_.meta.root);
    if (root->head.type == BRANCH && root->head.count == 0) {
        pager_.meta.root = root->child(0);
        pager_.meta.height--;
        pager_.release(root->head.id);
    }
}

/* ---------- Checking ---------- */

void BPlusTree::check() {
    std::set<uint32_t> seen{0};
    std::vector<uint32_t> leaves;
    uint64_t entries = 0;
    const auto need = [](bool ok, uint32_t page, const char *what) {
        if (!ok) throw DatabaseError("Page " + std::to_string(page) + ": " + what);
    };

    // Every key under a page has to be at least `low` and less than `high`
    const std::function<void(uint32_t, uint32_t, const int64_t *, const int64_t *)> visit = [&](uint32_t id, uint32_t depth, const int64_t *low, const int64_t *high) {
        need(id < pager_.meta.pages && seen.insert(id).second, id, "it's used twice, or doesn't exist");
        const Page page = pager_.peek(id);
        need(page.head.type == (depth == pager_.meta.height ? LEAF : BRANCH), id, "it's on the wrong level");
        for (uint32_t i = 0; i < page.head.count; i++) {
            need(i == 0 || page.key(i - 1) < page.key(i), id, "its keys are out of order");
            need((!low || page.key(i) >= *low) && (!high || page.key(i) < *high), id, "it has a key that belongs elsewhere");
        }
        if (page.head.type == LEAF) {
            leaves.push_back(id);
            entries += page.head.count;
            return;
        }
        need(page.head.count > 0 || depth > 1, id, "the root has only one child");
        for (uint32_t i = 0; i <= page.head.count; i++) {
            const int64_t from = i ? page.key(i - 1) : 0, to = i < page.head.count ? page.key(i) : 0;
            visit(page.child(i), depth + 1, i ? &from : low, i < page.head.count ? &to : high);
        }
    };
    visit(pager_.meta.root, 1, nullptr, nullptr);
    need(entries == pager_.meta.entries, 0, "it has the wrong number of records");

    for (size_t i = 0; i < leaves.size(); i++) need(pager_.peek(leaves[i]).head.link == (i + 1 < leaves.size() ? leaves[i + 1] : 0), leaves[i], "it points to the wrong next leaf");

    uint32_t unused = 0;
    for (uint32_t id = pager_.meta.first_unused; id != 0; id = pager_.peek(id).head.link, unused++) {
        need(id < pager_.meta.pages && seen.insert(id).second, id, "it's both used and unused");
        need(pager_.peek(id).head.type == UNUSED, id, "it should be unused");
    }
    need(unused == pager_.meta.unused && seen.size() == pager_.meta.pages, 0, "some pages are lost");
}
