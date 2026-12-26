# Disk-backed B+ tree database engine

A key-value database engine written from scratch in C++17. It keeps its records in a B+ tree of 4 KB pages, keeps the pages that are used most in memory, and doesn't lose a confirmed change when the power goes.

[![tests](https://github.com/Ashray666/bplus-tree-dbms/actions/workflows/tests.yml/badge.svg)](https://github.com/Ashray666/bplus-tree-dbms/actions/workflows/tests.yml)

**[Try it live](https://bplus-tree-dbms.vercel.app)** · Built by [Ashray Kiran](https://github.com/Ashray666)

[![A steel disk whose rings are the tree. It turns to find a character, a full page splits in two, and the power is cut in the middle of a save. What had been saved is still there](docs/assets/demo.webp)](https://bplus-tree-dbms.vercel.app)

The site runs this same engine, compiled to WebAssembly. Its rings are the real tree, with the names of 47,593 Unicode characters as its records.

## Start it

You need a C++17 compiler, on Linux or on Windows (MinGW-w64). There are no libraries to install.

```bash
git clone https://github.com/Ashray666/bplus-tree-dbms
cd bplus-tree-dbms
g++ -std=c++17 -O2 src/*.cpp -o bplus_dbms
./bplus_dbms my.db
```

```console
db> INSERT 1815 Ada Lovelace
Inserted 1815
db> INSERT 1906 Grace Hopper
Inserted 1906
db> SELECT 1906
Grace Hopper
db> RANGE 1800 1899
1815  Ada Lovelace
1 record
```

| Command | What it does |
|---|---|
| `INSERT <key> <value>` | Adds a record, or replaces its value |
| `SELECT <key>` | Finds one record |
| `RANGE <low> <high>` | Shows every record between two keys, in order |
| `DELETE <key>` | Removes a record |
| `BEGIN`, `COMMIT`, `ROLLBACK` | Makes many changes at once, all of them or none |
| `STATS` | Shows the size of the tree, and how often memory was enough |
| `CHECK` | Reads every page, and checks that it all fits together |
| `FLUSH` | Moves everything from the log into the database file |

You can also send it a file of commands: `./bplus_dbms my.db < commands.txt`. It exits with 1 if any of them failed.

## Use it in a program

```cpp
#include "src/bplus_tree.h"
#include <iostream>

int main() {
    BPlusTree db("people.db");
    db.insert(1906, "Grace Hopper"); // on the disk when this returns

    db.begin(); // many changes, one wait for the disk
    for (int year = 1950; year < 1960; year++) db.insert(year, "somebody");
    db.commit();

    std::string name;
    if (db.search(1906, name)) std::cout << name << "\n";
    db.scan(1900, 1999, [](int64_t, std::string_view value) { return value != "somebody"; });
}
```

Save it as `example.cpp`, and compile it with every file in `src/` except `main.cpp`.

## How it works

Each layer only knows the one below it.

| File | What it does |
|---|---|
| [`src/bplus_tree.cpp`](src/bplus_tree.cpp) | The tree. Pages split when they're full, and join when they're half empty and fit together |
| [`src/pager.cpp`](src/pager.cpp) | Keeps recently used pages in memory, and lets go of the one that hasn't been used for the longest time |
| [`src/log.cpp`](src/log.cpp) | The write-ahead log, which makes a change happen completely or not at all |
| [`src/page.cpp`](src/page.cpp) | How records are laid out in a page, and its checksum |
| [`src/disk.cpp`](src/disk.cpp) | Real files, and files in memory that can lose their power |

### How a change survives a power cut

1. Changed pages are added to the end of the log, `my.db-log`. The last one carries a mark that says the change is complete.
2. The engine waits until the disk says that the log is safe. Only then does `insert` or `commit` return.
3. Every 1,000 pages, and when the database is closed, the pages in the log are copied into the database file, and the log is emptied.

When a database is opened, the log is read from the start. Every entry's checksum covers the entry before it, so reading stops at the exact place where the power went. Changes without their mark are ignored.

## How it's tested

```bash
g++ -std=c++17 -O2 tests/tests.cpp src/bplus_tree.cpp src/pager.cpp src/log.cpp src/page.cpp src/disk.cpp -o engine_tests
./engine_tests                          # everything
./engine_tests power 20000              # only power cuts, and more of them
python3 tests/kill.py ./bplus_dbms 60   # kills the real program while it's saving
```

- **Power cuts.** A disk in memory stops at a random moment. Whatever wasn't safe yet is kept, lost or half written, at random, and sometimes the power goes again during recovery. In a run of 20,000, every confirmed change was there afterwards. A second test cuts the power at every single step of one piece of work, 60 different ways each.
- **Random work.** The engine and a `std::map` get the same random changes, transactions and restarts, and have to agree.
- **Damage.** One bit in the file is turned over, 500 times. It was noticed 500 times.

[GitHub Actions](https://github.com/Ashray666/bplus-tree-dbms/actions) repeats this on every push, with fewer power cuts, on Linux and Windows.

## How fast it is

A million records of about 20 bytes, added in random order, with 1 MB of memory. SQLite did the same work on the same computer, with the same amount of memory and the same promise about power cuts. These are the middle results of three runs.

| | This engine | SQLite 3.45 |
|---|---|---|
| Adding, in one transaction | 131,000 a second | 428,000 |
| Finding one at random | 332,000 a second | 544,000 |
| Reading all of them in order | 32 million a second | 18 million |
| Adding, each one safe on its own | 8,100 a second | 11,900 |
| Size of the file | 46.4 MB | 32.2 MB |

The tree has three levels. A look-up reads about one page from the disk, because the pages above it are nearly always in memory. To measure it on your own computer, see the top of [`benchmarks/bench.cpp`](benchmarks/bench.cpp).

SQLite also has to run SQL, and this engine also checks every page's checksum, so it isn't an exact comparison.

## What it doesn't do

- There's no SQL. Keys are whole numbers of 64 bits, and values are up to 1,000 bytes.
- One program can have a database open at a time, and it isn't safe to use from several threads.
- The file doesn't get smaller when you delete records. The space is used again for new ones.
- It can't open files made by the first version of this project.

## The site

It's plain HTML and JavaScript in [`site/`](site), with nothing to build. [`site/world.js`](site/world.js) draws the disk with three.js. To see it on your computer:

```bash
python3 -m http.server --directory site
```

Then open <http://localhost:8000>. After changing anything in `src/`, run [`scripts/build_web.sh`](scripts/build_web.sh) to compile it for the page again.

three.js has the MIT licence. Archivo, Martian Mono and the Noto fonts, which the characters on the disk were drawn with, have the SIL Open Font License. The character names come from the Unicode Character Database, under the [Unicode License](https://www.unicode.org/license.txt).
