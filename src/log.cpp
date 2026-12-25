#include "log.h"

Log::Log(std::unique_ptr<File> file) : file_(std::move(file)) {
    // Read until something doesn't add up. That's where the power went out.
    Entry e;
    Page page;
    while (file_->read(offset(end_), &e, sizeof e) == sizeof e && file_->read(offset(end_) + sizeof e, &page, PAGE_BYTES) == PAGE_BYTES) {
        if (e.checksum != seal(e, page) || !page.is_sound() || page.head.id != e.page_id) break;
        added_[e.page_id] = end_++;
        chain_ = e.checksum;
        if (e.is_last) {
            for (auto [id, n] : added_) newest_[id] = n;
            added_.clear();
            committed_end_ = end_;
            committed_chain_ = chain_;
        }
    }
    rollback(); // whatever comes after the last finished change
}

uint32_t Log::seal(const Entry &e, const Page &page) const {
    const uint32_t parts[] = {e.page_id, e.is_last, page.head.checksum};
    return crc32(parts, sizeof parts, chain_);
}

bool Log::read(uint32_t page_id, Page &out) {
    auto it = added_.find(page_id);
    if (it == added_.end() && (it = newest_.find(page_id)) == newest_.end()) return false;
    if (file_->read(offset(it->second) + sizeof(Entry), &out, PAGE_BYTES) != PAGE_BYTES) throw DatabaseError("The log ends too early");
    return true;
}

void Log::add(const Page &page, bool is_last) {
    check_usable();
    struct {
        Entry entry;
        Page page;
    } block{{page.head.id, is_last, 0}, page};
    static_assert(sizeof block == sizeof(Entry) + PAGE_BYTES, "An entry and its page are written in one go");
    block.page.seal();
    block.entry.checksum = seal(block.entry, block.page);
    file_->write(offset(end_), &block, sizeof block);
    added_[page.head.id] = end_++;
    chain_ = block.entry.checksum;
}

void Log::append(const Page &page) { add(page, false); }

void Log::commit(const Page &page) {
    add(page, true);
    try {
        file_->sync();
    } catch (...) {
        broken_ = true; // nobody can know what reached the disk, so nothing more may be built on top of it
        throw;
    }
    for (auto [id, n] : added_) newest_[id] = n;
    added_.clear();
    committed_end_ = end_;
    committed_chain_ = chain_;
}

void Log::rollback() {
    added_.clear();
    end_ = committed_end_;
    chain_ = committed_chain_;
}

void Log::checkpoint(File &database) {
    check_usable();
    if (newest_.empty()) return;
    Page page;
    for (auto [id, n] : newest_) {
        read(id, page);
        database.write(uint64_t{id} * PAGE_BYTES, &page, PAGE_BYTES);
    }
    database.sync(); // only now can the log let go of them
    file_->truncate(0);
    try {
        // Without this wait, a power cut could bring back the first part of the old log under the first new entries,
        // and old pages would be copied over newer ones
        file_->sync();
    } catch (...) {
        broken_ = true;
        throw;
    }
    end_ = committed_end_ = 0;
    chain_ = committed_chain_ = 0;
    newest_.clear();
}

void Log::check_usable() const {
    if (broken_) throw DatabaseError("Saving failed earlier, so the database has to be opened again");
}
