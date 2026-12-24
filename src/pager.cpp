#include "pager.h"
#include <cstring>
#include <stdexcept>

Pager::Pager(const std::string &filename, size_t pool_capacity)
    : filename_(filename), capacity_(pool_capacity < 4 ? 4 : pool_capacity) {
    file_.open(filename_, std::ios::in | std::ios::out | std::ios::binary);
    if (!file_.is_open()) {
        std::ofstream create_file(filename_, std::ios::binary);
        create_file.close();
        file_.open(filename_, std::ios::in | std::ios::out | std::ios::binary);
    }
    if (!file_.is_open()) {
        throw std::runtime_error("Failed to open database file: " + filename_);
    }

    file_.seekg(0, std::ios::end);
    std::streampos file_size = file_.tellg();
    if (file_size > 0) {
        num_pages_ = static_cast<uint32_t>(file_size / PAGE_SIZE);
    }
}

Pager::~Pager() {
    if (file_.is_open()) {
        flush_all();
        file_.close();
    }
}

void Pager::flush_frame(Frame &frame) {
    if (!frame.dirty) return;
    file_.clear();
    file_.seekp(static_cast<std::streamoff>(frame.page_id) * PAGE_SIZE, std::ios::beg);
    file_.write(reinterpret_cast<const char *>(frame.page.data), PAGE_SIZE);
    frame.dirty = false;
    stats_.disk_writes++;
}

void Pager::evict_if_full() {
    if (lru_list_.size() < capacity_) return;
    Frame &victim = lru_list_.back();
    flush_frame(victim);
    cache_map_.erase(victim.page_id);
    lru_list_.pop_back();
    stats_.evictions++;
}

bool Pager::read_page(uint32_t page_id, Page &out) {
    if (page_id >= num_pages_) {
        return false;
    }

    auto it = cache_map_.find(page_id);
    if (it != cache_map_.end()) {
        lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
        out = it->second->page;
        stats_.cache_hits++;
        return true;
    }

    stats_.cache_misses++;
    evict_if_full();

    Frame frame{};
    frame.page_id = page_id;
    frame.dirty = false;
    std::memset(frame.page.data, 0, PAGE_SIZE);

    file_.clear();
    file_.seekg(static_cast<std::streamoff>(page_id) * PAGE_SIZE, std::ios::beg);
    file_.read(reinterpret_cast<char *>(frame.page.data), PAGE_SIZE);
    stats_.disk_reads++;

    lru_list_.push_front(frame);
    cache_map_[page_id] = lru_list_.begin();
    out = frame.page;
    return true;
}

void Pager::write_page(uint32_t page_id, const Page &in) {
    auto it = cache_map_.find(page_id);
    if (it != cache_map_.end()) {
        it->second->page = in;
        it->second->dirty = true;
        lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
    } else {
        evict_if_full();
        Frame frame{};
        frame.page_id = page_id;
        frame.dirty = true;
        frame.page = in;
        lru_list_.push_front(frame);
        cache_map_[page_id] = lru_list_.begin();
    }

    if (page_id >= num_pages_) {
        num_pages_ = page_id + 1;
    }
}

uint32_t Pager::allocate_page() {
    uint32_t id = num_pages_++;
    Page empty{};
    std::memset(empty.data, 0, PAGE_SIZE);
    write_page(id, empty);
    return id;
}

void Pager::flush_all() {
    for (auto &frame : lru_list_) {
        flush_frame(frame);
    }
    file_.flush();
}
