#include "bplus_tree.h"

#include <algorithm>
#include <iostream>
#include <sstream>

#ifdef _WIN32
#include <io.h>
#define isatty _isatty
#else
#include <unistd.h>
#endif

static const char HELP[] = "  INSERT <key> <value>   Add a record, or replace its value\n"
                           "  SELECT <key>           Find one record\n"
                           "  RANGE <low> <high>     Every record between two keys, in order\n"
                           "  DELETE <key>           Remove a record\n"
                           "  BEGIN                  Start a transaction\n"
                           "  COMMIT                 Keep everything since BEGIN\n"
                           "  ROLLBACK               Undo everything since BEGIN\n"
                           "  STATS                  Size of the tree, and use of the memory and the disk\n"
                           "  CHECK                  Read everything, and check that it fits together\n"
                           "  FLUSH                  Move everything from the log into the database file\n"
                           "  EXIT\n"
                           "A key is a whole number. A value is text of up to 1000 bytes.\n";

/** Reads exactly these keys and nothing after them. */
template <typename... Keys> static void read_keys(std::istringstream &in, const std::string &usage, Keys &...keys) {
    std::string more;
    if (!(in >> ... >> keys) || in >> more) throw DatabaseError("Usage: " + usage);
}

static void show_stats(BPlusTree &db) {
    const PagerStats &s = db.buffer_stats();
    std::cout << db.entry_count() << " records, " << db.height() << (db.height() == 1 ? " level, " : " levels, ") << db.page_count() << " pages of 4096 bytes, "
              << db.unused_pages() << " of them unused\n"
              << "Since it was opened: " << s.cache_hits << " pages found in memory, " << s.disk_reads << " read from the disk, " << s.disk_writes << " written\n";
}

/** Runs one command. Says false when it's time to stop. */
static bool run(BPlusTree &db, const std::string &line) {
    std::istringstream in(line);
    std::string command;
    if (!(in >> command)) return true;
    std::transform(command.begin(), command.end(), command.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });

    int64_t key = 0, high = 0;
    if (command == "INSERT") {
        std::string value;
        if (!(in >> key) || (in.peek() != EOF && !std::isspace(in.peek()))) throw DatabaseError("Usage: INSERT <key> <value>");
        std::getline(in >> std::ws, value);
        std::cout << (db.insert(key, value) ? "Inserted " : "Updated ") << key << "\n";
    } else if (command == "SELECT") {
        read_keys(in, "SELECT <key>", key);
        std::string value;
        if (db.search(key, value)) std::cout << value << "\n";
        else std::cout << "There's no record " << key << "\n";
    } else if (command == "RANGE") {
        read_keys(in, "RANGE <low> <high>", key, high);
        uint64_t count = 0;
        db.scan(key, high, [&](int64_t k, std::string_view value) {
            std::cout << k << "  " << value << "\n";
            count++;
            return true;
        });
        std::cout << count << (count == 1 ? " record\n" : " records\n");
    } else if (command == "DELETE") {
        read_keys(in, "DELETE <key>", key);
        if (db.remove(key)) std::cout << "Deleted " << key << "\n";
        else std::cout << "There's no record " << key << "\n";
    } else if (command == "BEGIN") {
        db.begin();
        std::cout << "Started\n";
    } else if (command == "COMMIT") {
        db.commit();
        std::cout << "Saved\n";
    } else if (command == "ROLLBACK") {
        db.rollback();
        std::cout << "Undone\n";
    } else if (command == "STATS") {
        show_stats(db);
    } else if (command == "CHECK") {
        db.check();
        std::cout << "Everything fits together\n";
    } else if (command == "FLUSH") {
        db.flush();
        std::cout << "Moved into the database file\n";
    } else if (command == "HELP") {
        std::cout << HELP;
    } else if (command == "EXIT" || command == "QUIT") {
        return false;
    } else {
        throw DatabaseError("There's no command " + command + ". HELP lists them all");
    }
    return true;
}

int main(int argc, char **argv) {
    if (argc != 2 || argv[1][0] == '-') {
        std::cerr << "Usage: bplus_dbms <file>\n\nThen type commands, or send them in from a file:\n" << HELP;
        return argc == 2 && std::string(argv[1]) == "--help" ? 0 : 2;
    }
    const bool by_hand = isatty(0);
    bool all_well = true;
    try {
        BPlusTree db(argv[1]);
        if (by_hand) std::cout << argv[1] << " has " << db.entry_count() << (db.entry_count() == 1 ? " record" : " records") << ". Type HELP for the commands.\n";
        std::string line;
        while ((!by_hand || std::cout << "db> " << std::flush) && std::getline(std::cin, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            try {
                if (!run(db, line)) break;
            } catch (const DatabaseError &e) {
                std::cout << std::flush;
                std::cerr << e.what() << "\n";
                all_well = false;
            }
        }
        if (db.in_transaction()) {
            std::cerr << "The transaction was never committed, so it was undone\n";
            all_well = false;
        }
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
    return all_well ? 0 : 1;
}
