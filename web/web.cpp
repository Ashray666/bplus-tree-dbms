// The engine, for the website. The database is in memory there, on a disk that can lose its power.
#include "../src/bplus_tree.h"

#include <cstdlib>
#include <functional>

#define EXPORT extern "C" __attribute__((visibility("default")))

namespace {

constexpr size_t MEMORY = 64; // pages
MemoryDisk disk;
std::unique_ptr<BPlusTree> db;
std::vector<Pager::Event> events;
std::string answer; // the last result, as JSON

void open() {
    db = std::make_unique<BPlusTree>(disk, "site.db", MEMORY);
    db->pager().watcher = &events;
}

std::string quote(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) < 32) out += ' ';
        else out += c;
    }
    return out + '"';
}

template <typename List, typename Item> std::string list(const List &items, Item item) {
    std::string out = "[";
    for (const auto &i : items) {
        if (out.size() > 1) out += ',';
        out += item(i);
    }
    return out + ']';
}

/** Runs something, and returns its result together with every page it asked for. */
const char *tell(const std::function<std::string()> &what) {
    events.clear();
    std::string result, error;
    try {
        result = what();
    } catch (const std::exception &e) {
        error = e.what();
    }
    const auto pages = list(events, [](const Pager::Event &e) { return "[" + std::to_string(e.page) + (e.from_disk ? ",1]" : ",0]"); });
    const auto hot = list(db->pager().in_memory(), [](uint32_t id) { return std::to_string(id); });
    answer = "{\"result\":" + (result.empty() ? "null" : result) + ",\"error\":" + quote(error) + ",\"pages\":" + pages + ",\"hot\":" + hot +
             ",\"entries\":" + std::to_string(db->entry_count()) + ",\"count\":" + std::to_string(db->page_count() - db->unused_pages()) +
             ",\"log\":" + std::to_string(db->pager().log_length()) + "}";
    return answer.c_str();
}

/** The tree without the records: every page, what's under it, and how full it is. */
std::string describe(uint32_t id) {
    const Page page = db->pager().peek(id);
    std::string out = "{\"id\":" + std::to_string(id) + ",\"fill\":" + std::to_string(page.used() * 100 / Page::CAPACITY) + ",\"count\":" + std::to_string(page.head.count);
    if (page.head.type == LEAF) return out + ",\"first\":" + (page.head.count ? std::to_string(page.key(0)) : "null") + "}";
    out += ",\"keys\":[";
    for (uint32_t i = 0; i < page.head.count; i++) out += (i ? "," : "") + std::to_string(page.key(i));
    out += "],\"children\":[";
    for (uint32_t i = 0; i <= page.head.count; i++) out += (i ? "," : "") + describe(page.child(i));
    return out + "]}";
}

} // namespace

EXPORT void *allocate(size_t size) { return std::malloc(size); }
EXPORT void release(void *p) { std::free(p); }

/** Starts a new database from lines of text. A line is a name, or "=" and the key of the next line. */
EXPORT int load(const char *text, size_t size) {
    disk = MemoryDisk();
    open();
    db->begin();
    int64_t key = 0;
    for (size_t at = 0; at < size;) {
        const std::string_view rest(text + at, size - at);
        const std::string_view line = rest.substr(0, rest.find('\n'));
        at += line.size() + 1;
        if (!line.empty() && line[0] == '=') key = std::strtoll(std::string(line.substr(1)).c_str(), nullptr, 10);
        else db->insert(key++, line);
    }
    db->commit();
    db.reset(); // so that it starts with nothing in memory
    open();
    return static_cast<int>(db->entry_count());
}

EXPORT const char *find(double key) {
    return tell([&] {
        std::string value;
        return db->search(static_cast<int64_t>(key), value) ? quote(value) : "";
    });
}

EXPORT const char *save(double key, const char *text, size_t size) {
    return tell([&] { return db->insert(static_cast<int64_t>(key), {text, size}) ? "true" : "false"; });
}

EXPORT const char *drop(double key) {
    return tell([&] { return db->remove(static_cast<int64_t>(key)) ? "true" : "false"; });
}

EXPORT const char *layout() {
    static std::string tree;
    tree = describe(db->root_page_id());
    return tree.c_str();
}

/** Saves one record after another until the power goes, then starts again with whatever the disk still has. */
EXPORT const char *pull_the_plug(double first_key, uint32_t steps, uint32_t seed) {
    const uint64_t before = db->entry_count();
    uint64_t confirmed = 0;
    disk.cut_after(steps);
    try {
        while (true) {
            db->insert(static_cast<int64_t>(first_key) + static_cast<int64_t>(confirmed), "Saved before the power went");
            confirmed++;
        }
    } catch (const PowerCut &) {
    }
    db.release(); // no goodbye: a program that has lost its power doesn't close its files
    disk.lose_power(seed);
    return tell([&] {
        open();
        const uint32_t replayed = db->pager().log_length();
        db->check();
        const bool last_one_too = db->entry_count() == before + confirmed + 1;
        const bool good = last_one_too || db->entry_count() == before + confirmed;
        return "{\"confirmed\":" + std::to_string(confirmed) + ",\"kept\":" + std::to_string(db->entry_count() - before) + ",\"unfinishedKept\":" + (last_one_too ? "true" : "false") +
               ",\"replayed\":" + std::to_string(replayed) + ",\"good\":" + (good ? "true" : "false") + "}";
    });
}
