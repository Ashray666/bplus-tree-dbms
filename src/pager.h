#ifndef PAGER_H
#define PAGER_H

#include <cstdint>
#include <fstream>
#include <list>
#include <string>
#include <unordered_map>

constexpr uint32_t PAGE_SIZE = 4096;

struct Page {
    uint8_t data[PAGE_SIZE];
};

struct PagerStats {
    uint64_t cache_hits = 0;
    uint64_t cache_misses = 0;
    uint64_t evictions = 0;
    uint64_t disk_reads = 0;
    uint64_t disk_writes = 0;
};

class Pager {
public:
    explicit Pager(const std::string &filename, size_t pool_capacity = 32);
    ~Pager();

    bool read_page(uint32_t page_id, Page &out);
    void write_page(uint32_t page_id, const Page &in);
    uint32_t allocate_page();
    void flush_all();

    uint32_t num_pages() const { return num_pages_; }
    PagerStats stats() const { return stats_; }

private:
    struct Frame {
        uint32_t page_id;
        bool dirty;
        Page page;
    };

    void flush_frame(Frame &frame);
    void evict_if_full();

    std::string filename_;
    std::fstream file_;
    size_t capacity_;
    uint32_t num_pages_ = 0;
    PagerStats stats_;

    std::list<Frame> lru_list_;
    std::unordered_map<uint32_t, std::list<Frame>::iterator> cache_map_;
};

#endif
