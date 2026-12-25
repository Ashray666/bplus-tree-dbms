// Keeps the pages that were used most recently in memory, so that most reads never touch the disk.
#ifndef PAGER_H
#define PAGER_H

#include "disk.h"
#include "log.h"
#include "page.h"
#include <list>
#include <string>
#include <unordered_map>

struct PagerStats {
    uint64_t cache_hits = 0;
    uint64_t cache_misses = 0;
    uint64_t evictions = 0;
    uint64_t disk_reads = 0;  // pages, from the database file or the log
    uint64_t disk_writes = 0; // pages, into the log
};

/** What page 0 says about the rest. */
struct Meta {
    uint32_t root = 0;
    uint32_t pages = 1;        // how many there are, this one included
    uint32_t first_unused = 0; // a chain of pages that can be used again
    uint32_t unused = 0;
    uint64_t entries = 0;
    uint32_t height = 1;
    uint32_t reserved = 0;
};

class Pager {
    struct Frame {
        Page page;
        bool dirty = false;
        int in_use = 0; // while somebody holds it, it has to stay in memory
    };

public:
    /** A page that stays in memory for as long as you hold this. */
    class Ref {
    public:
        explicit Ref(Frame &f) : frame_(&f) { frame_->in_use++; }
        Ref(const Ref &o) : frame_(o.frame_) { frame_->in_use++; }
        Ref &operator=(Ref o) {
            std::swap(frame_, o.frame_);
            return *this;
        }
        ~Ref() { frame_->in_use--; }
        const Page *operator->() const { return &frame_->page; }
        const Page &operator*() const { return frame_->page; }
        /** The same page, to change. It will be saved with the next commit. */
        Page &edit() {
            frame_->dirty = true;
            return frame_->page;
        }

    private:
        Frame *frame_;
    };

    Pager(Disk &disk, const std::string &name, size_t capacity);

    Ref get(uint32_t id);
    /** A fresh page: one that's no longer used, or else a new one at the end. */
    Ref allocate(PageType type);
    void release(uint32_t id);

    /** Makes everything since the last commit safe, all of it or none. */
    void commit();
    void rollback();
    /** Moves everything from the log into the database file. */
    void checkpoint();

    Meta meta;
    const PagerStats &stats() const { return stats_; }
    uint32_t log_length() const { return log_.length(); }

    /** For the website: which pages were asked for, and whether they were in memory. */
    struct Event {
        uint32_t page;
        bool from_disk;
    };
    std::vector<Event> *watcher = nullptr;
    /** The pages in memory, the most recently used one first. */
    std::vector<uint32_t> in_memory() const;
    /** Looks at a page without this counting as a use of it. */
    Page peek(uint32_t id);

private:
    Frame &load(uint32_t id, bool is_new);
    void make_room();
    void read_page(uint32_t id, Page &out);
    void read_meta();
    void write_meta(Page &page) const;

    std::unique_ptr<File> file_;
    Log log_;
    size_t capacity_;
    Meta saved_meta_;
    PagerStats stats_;
    std::list<Frame> frames_; // most recently used first
    std::unordered_map<uint32_t, std::list<Frame>::iterator> where_;
};

#endif
