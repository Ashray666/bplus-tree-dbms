#include "page.h"

#include <array>

void Page::clear(uint32_t id, PageType type) {
    std::memset(static_cast<void *>(this), 0, sizeof *this);
    head.id = id;
    head.type = type;
    head.cells_at = PAGE_BYTES;
}

uint32_t Page::find(int64_t wanted) const {
    uint32_t low = 0, high = head.count;
    while (low < high) {
        const uint32_t middle = (low + high) / 2;
        if (key(middle) < wanted) low = middle + 1;
        else high = middle;
    }
    return low;
}

uint32_t Page::child_for(int64_t wanted) const {
    const uint32_t i = find(wanted);
    return i < head.count && key(i) == wanted ? i + 1 : i;
}

void Page::insert(uint32_t i, int64_t key, std::string_view value) {
    const uint32_t size = static_cast<uint32_t>(10 + value.size());
    if (head.cells_at - slots_end() < size + 2) compact();
    head.cells_at = static_cast<uint16_t>(head.cells_at - size);
    store<int64_t>(head.cells_at, key);
    store<uint16_t>(head.cells_at + 8, static_cast<uint16_t>(value.size()));
    std::memcpy(bytes() + head.cells_at + 10, value.data(), value.size());

    char *slots = bytes() + sizeof(Header);
    std::memmove(slots + (i + 1) * 2, slots + i * 2, (head.count - i) * 2);
    store<uint16_t>(static_cast<uint32_t>(sizeof(Header) + i * 2), head.cells_at);
    head.count++;
}

void Page::remove(uint32_t i) {
    head.gaps = static_cast<uint16_t>(head.gaps + 10 + value(i).size());
    char *slots = bytes() + sizeof(Header);
    std::memmove(slots + i * 2, slots + (i + 1) * 2, (head.count - i - 1) * 2);
    head.count--;
}

/** Pushes the cells back together, so that all the free space is in one piece. */
void Page::compact() {
    const Page old = *this;
    head.cells_at = PAGE_BYTES;
    head.gaps = 0;
    for (uint32_t i = 0; i < head.count; i++) {
        const uint32_t size = static_cast<uint32_t>(10 + old.value(i).size());
        head.cells_at = static_cast<uint16_t>(head.cells_at - size);
        std::memcpy(bytes() + head.cells_at, old.bytes() + old.slot(i), size);
        store<uint16_t>(static_cast<uint32_t>(sizeof(Header) + i * 2), head.cells_at);
    }
}

void Page::seal() { head.checksum = crc32(bytes() + 4, PAGE_BYTES - 4); }

bool Page::is_sound() const {
    if (head.checksum != crc32(bytes() + 4, PAGE_BYTES - 4)) return false;
    if (head.type == META || head.type == UNUSED) return true;
    if ((head.type != LEAF && head.type != BRANCH) || head.cells_at > PAGE_BYTES || slots_end() > head.cells_at) return false;
    for (uint32_t i = 0; i < head.count; i++) {
        const uint32_t at = slot(i);
        if (at < head.cells_at || at + 10 > PAGE_BYTES || at + 10 + value(i).size() > PAGE_BYTES) return false;
        if (head.type == BRANCH && value(i).size() != 4) return false;
    }
    return true;
}

uint32_t crc32(const void *data, size_t size, uint32_t before) {
    // Table 0 moves the checksum on by one byte. The others do it for a byte that has 1 to 7 more behind it, so eight
    // bytes can be done at once.
    static const auto tables = [] {
        std::array<std::array<uint32_t, 256>, 8> t{};
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int bit = 0; bit < 8; bit++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[0][i] = c;
        }
        for (size_t n = 1; n < 8; n++) {
            for (uint32_t i = 0; i < 256; i++) t[n][i] = t[0][t[n - 1][i] & 255] ^ (t[n - 1][i] >> 8);
        }
        return t;
    }();
    uint32_t c = ~before;
    auto *p = static_cast<const uint8_t *>(data);
    for (; size >= 8; size -= 8, p += 8) {
        c = tables[7][p[0] ^ (c & 255)] ^ tables[6][p[1] ^ (c >> 8 & 255)] ^ tables[5][p[2] ^ (c >> 16 & 255)] ^ tables[4][p[3] ^ (c >> 24)] ^
            tables[3][p[4]] ^ tables[2][p[5]] ^ tables[1][p[6]] ^ tables[0][p[7]];
    }
    for (; size > 0; size--, p++) c = tables[0][(c ^ *p) & 255] ^ (c >> 8);
    return ~c;
}
