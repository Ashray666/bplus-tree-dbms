// The write-ahead log. A changed page is written here first, never straight into the database file.
//
//   | page | page | page + "that's all of it" | page | ...
//
// If the power goes in the middle of a change, the mark at the end is missing, and the change never happened.
// If the mark is there, the change is complete, even if the database file hasn't heard of it yet. Each entry's
// checksum also covers the one before it, so an entry left over from earlier can't pass for a new one.
#ifndef LOG_H
#define LOG_H

#include "disk.h"
#include "page.h"
#include <unordered_map>

class Log {
public:
    /** Opens the log, and finds every finished change in it. */
    explicit Log(std::unique_ptr<File> file);

    /** Gets the newest copy of a page, if the log has one. */
    bool read(uint32_t page_id, Page &out);

    /** Adds a page. It counts once commit() has been called. */
    void append(const Page &page);
    /** Adds the last page of a change, and waits until all of it is safe. */
    void commit(const Page &page);
    /** Forgets what was added since the last commit. */
    void rollback();

    /** Copies everything into the database file, then empties the log. */
    void checkpoint(File &database);

    /** How many pages have been written since it was last emptied. */
    uint32_t length() const { return end_; }

private:
    struct Entry { // in front of every page
        uint32_t page_id;
        uint32_t is_last;
        uint32_t checksum; // covers this, the page's own checksum, and the entry before it
    };
    static uint64_t offset(uint32_t n) { return uint64_t{n} * (sizeof(Entry) + PAGE_BYTES); }
    uint32_t seal(const Entry &e, const Page &page) const;
    void add(const Page &page, bool is_last);
    void check_usable() const;

    std::unique_ptr<File> file_;
    uint32_t end_ = 0, committed_end_ = 0;    // how many entries, and how many of them are finished changes
    uint32_t chain_ = 0, committed_chain_ = 0; // the checksum of the last entry
    std::unordered_map<uint32_t, uint32_t> newest_, added_; // page -> entry: finished, and since the last commit
    bool broken_ = false;
};

#endif
