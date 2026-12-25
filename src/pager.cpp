#include "pager.h"

#include <algorithm>
#include <iterator>

namespace {

constexpr char MAGIC[16] = "B+ tree pages 2";
constexpr uint32_t CHECKPOINT_AT = 1000; // pages in the log, about 4 MB

/** Looks before anything is written, so that opening the wrong file by mistake does it no harm. */
std::unique_ptr<File> open_database(Disk &disk, const std::string &name) {
    auto file = disk.open(name);
    char start[sizeof(Page::Header) + sizeof MAGIC] = {};
    if (file->size() > 0) {
        file->read(0, start, sizeof start);
        // Nothing but zeros is what's left when the power goes during the very first checkpoint. The log knows the rest.
        const bool blank = std::all_of(std::begin(start), std::end(start), [](char c) { return c == 0; });
        if (!blank && std::memcmp(start + sizeof(Page::Header), MAGIC, sizeof MAGIC) != 0) throw DatabaseError(name + " isn't a database, so it was left alone");
    }
    return file;
}

} // namespace

Pager::Pager(Disk &disk, const std::string &name, size_t capacity)
    : file_(open_database(disk, name)), log_(disk.open(name + "-log")), capacity_(std::max<size_t>(capacity, 8)) {
    Page page;
    const bool exists = file_->size() > 0 || log_.read(0, page);
    if (exists) read_meta();
    else {
        meta.root = allocate(LEAF)->head.id;
        commit();
    }
    stats_ = {};
}

void Pager::read_meta() {
    Ref page = get(0);
    if (page->head.type != META || std::memcmp(page->body, MAGIC, sizeof MAGIC) != 0) throw DatabaseError("Page 0 doesn't describe a database");
    std::memcpy(&meta, page->body + sizeof MAGIC, sizeof meta);
    saved_meta_ = meta;
}

void Pager::write_meta(Page &page) const {
    page.clear(0, META);
    std::memcpy(page.body, MAGIC, sizeof MAGIC);
    std::memcpy(page.body + sizeof MAGIC, &meta, sizeof meta);
}

Pager::Ref Pager::get(uint32_t id) { return Ref(load(id, false)); }

Pager::Frame &Pager::load(uint32_t id, bool is_new) {
    if (auto it = where_.find(id); it != where_.end()) {
        frames_.splice(frames_.begin(), frames_, it->second);
        stats_.cache_hits++;
        if (watcher) watcher->push_back({id, false});
        return frames_.front();
    }
    make_room();
    frames_.emplace_front();
    Frame &f = frames_.front();
    try {
        if (!is_new) {
            stats_.cache_misses++;
            stats_.disk_reads++;
            read_page(id, f.page);
        }
    } catch (...) {
        frames_.pop_front();
        throw;
    }
    if (watcher) watcher->push_back({id, !is_new});
    where_[id] = frames_.begin();
    return f;
}

void Pager::read_page(uint32_t id, Page &out) {
    if (!log_.read(id, out) && file_->read(uint64_t{id} * PAGE_BYTES, &out, PAGE_BYTES) != PAGE_BYTES) throw DatabaseError("Page " + std::to_string(id) + " is missing");
    if (!out.is_sound() || out.head.id != id) throw DatabaseError("Page " + std::to_string(id) + " is damaged");
}

Page Pager::peek(uint32_t id) {
    if (auto it = where_.find(id); it != where_.end()) return it->second->page;
    Page page;
    read_page(id, page);
    return page;
}

/** Lets go of the page that nobody has used for the longest time. */
void Pager::make_room() {
    if (frames_.size() < capacity_) return;
    for (auto it = std::prev(frames_.end());; --it) {
        if (it->in_use == 0) {
            if (it->dirty) { // only as far as the log, where it doesn't count until the commit
                log_.append(it->page);
                stats_.disk_writes++;
            }
            where_.erase(it->page.head.id);
            frames_.erase(it);
            stats_.evictions++;
            return;
        }
        if (it == frames_.begin()) return; // everything is in use, so go over the limit for a moment
    }
}

Pager::Ref Pager::allocate(PageType type) {
    uint32_t id = meta.first_unused;
    if (id != 0) {
        meta.first_unused = get(id)->head.link;
        meta.unused--;
    } else {
        id = meta.pages++;
    }
    Ref page(load(id, true));
    page.edit().clear(id, type);
    return page;
}

void Pager::release(uint32_t id) {
    Page &page = get(id).edit();
    page.clear(id, UNUSED);
    page.head.link = meta.first_unused;
    meta.first_unused = id;
    meta.unused++;
}

void Pager::commit() {
    const bool changed = std::memcmp(&meta, &saved_meta_, sizeof meta) != 0 || std::any_of(frames_.begin(), frames_.end(), [](const Frame &f) { return f.dirty; });
    if (!changed) return;
    try {
        for (auto &f : frames_) {
            if (!f.dirty || f.page.head.id == 0) continue;
            log_.append(f.page);
            f.dirty = false;
            stats_.disk_writes++;
        }
        // Page 0 always goes last, and carries the mark that says the change is complete
        Ref first(load(0, true));
        write_meta(first.edit());
        log_.commit(*first);
        stats_.disk_writes++;
    } catch (...) {
        rollback();
        throw;
    }
    frames_.front().dirty = false;
    saved_meta_ = meta;
    if (log_.length() < CHECKPOINT_AT) return;
    try {
        checkpoint();
    } catch (const DatabaseError &) {
        // This change is safe in the log already. The next commit tries again.
    }
}

void Pager::rollback() {
    log_.rollback();
    meta = saved_meta_;
    // A page may have gone to the log and come back, looking clean but still unsaved, so everything is read again
    frames_.clear();
    where_.clear();
}

void Pager::checkpoint() { log_.checkpoint(*file_); }

std::vector<uint32_t> Pager::in_memory() const {
    std::vector<uint32_t> ids;
    for (const auto &f : frames_) ids.push_back(f.page.head.id);
    return ids;
}
