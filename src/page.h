// One page: 4096 bytes, the smallest piece that's ever read or written.
//
//   | header | slot slot slot ->        free        <- cell cell cell |
//
// A cell holds a key and what belongs to it. The slots are the cells' positions, in the order of their keys, so
// putting a new key in the middle moves a few two-byte slots and no cells.
#ifndef PAGE_H
#define PAGE_H

#include <cstdint>
#include <cstring>
#include <string_view>

constexpr uint32_t PAGE_BYTES = 4096;
constexpr uint32_t MAX_VALUE = 1000; // so that at least four records fit in a page

enum PageType : uint8_t { META = 1, BRANCH = 2, LEAF = 3, UNUSED = 4 };

struct Page {
    struct Header {
        uint32_t checksum;   // of everything after it
        uint32_t id;         // so a page that ends up in the wrong place is noticed
        uint32_t link;       // leaf: the next leaf. branch: the child before the first key. unused: the next unused page
        uint16_t count;      // how many cells
        uint16_t cells_at;   // where the cells begin
        uint16_t gaps;       // bytes between the cells, left by removed ones
        uint8_t type;
        uint8_t reserved;
    };
    Header head;
    uint8_t body[PAGE_BYTES - sizeof(Header)];

    void clear(uint32_t id, PageType type);

    int64_t key(uint32_t i) const { return load<int64_t>(slot(i)); }
    std::string_view value(uint32_t i) const { return {bytes() + slot(i) + 10, load<uint16_t>(slot(i) + 8)}; }
    /** A branch has one more child than it has keys. Child 0 is the one before the first key. */
    uint32_t child(uint32_t i) const { return i == 0 ? head.link : load<uint32_t>(slot(i - 1) + 10); }

    /** The first cell whose key isn't less than this one. */
    uint32_t find(int64_t key) const;
    /** Which child to go down to for this key. */
    uint32_t child_for(int64_t key) const;

    /** How much room there is for one more cell and its slot. */
    uint32_t room() const { return head.cells_at - slots_end() + head.gaps; }
    uint32_t used() const { return PAGE_BYTES - sizeof(Header) - room(); }
    static uint32_t cost(size_t value_size) { return static_cast<uint32_t>(12 + value_size); } // key 8, length 2, slot 2
    static constexpr uint32_t CAPACITY = PAGE_BYTES - sizeof(Header);

    /** Adds a cell at position i. There has to be room for it. */
    void insert(uint32_t i, int64_t key, std::string_view value);
    void insert_child(uint32_t i, int64_t key, uint32_t child) { insert(i, key, {reinterpret_cast<const char *>(&child), sizeof child}); }
    void remove(uint32_t i);

    void seal();          // works out the checksum
    bool is_sound() const; // checks it, and that nothing in here points outside the page

private:
    const char *bytes() const { return reinterpret_cast<const char *>(this); }
    char *bytes() { return reinterpret_cast<char *>(this); }
    uint32_t slots_end() const { return sizeof(Header) + head.count * 2u; }
    uint16_t slot(uint32_t i) const { return load<uint16_t>(sizeof(Header) + i * 2); }
    void compact();

    template <typename T> T load(uint32_t at) const {
        T v;
        std::memcpy(&v, bytes() + at, sizeof v);
        return v;
    }
    template <typename T> void store(uint32_t at, T v) { std::memcpy(bytes() + at, &v, sizeof v); }
};
static_assert(sizeof(Page) == PAGE_BYTES, "A page has to be exactly one page long");

/** CRC-32, the checksum that zip files use. */
uint32_t crc32(const void *data, size_t size, uint32_t before = 0);

#endif
