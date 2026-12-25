// Files, as the database sees them. There are two kinds: real ones, and ones that live in memory and can lose their
// power on purpose, which is how the tests and the website cut the power.
#ifndef DISK_H
#define DISK_H

#include <cstdint>
#include <map>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

struct DatabaseError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class File {
public:
    virtual ~File() = default;
    virtual uint64_t size() = 0;
    /** Reads up to `count` bytes, and says how many there were. */
    virtual size_t read(uint64_t offset, void *to, size_t count) = 0;
    virtual void write(uint64_t offset, const void *from, size_t count) = 0;
    /** Comes back once everything written so far would survive a power cut. */
    virtual void sync() = 0;
    virtual void truncate(uint64_t size) = 0;
};

class Disk {
public:
    virtual ~Disk() = default;
    /** Opens a file, and makes it if it isn't there. Only one program can have it open. */
    virtual std::unique_ptr<File> open(const std::string &name) = 0;
};

class RealDisk : public Disk {
public:
    std::unique_ptr<File> open(const std::string &name) override;
};

struct PowerCut : std::runtime_error {
    PowerCut() : std::runtime_error("The power went out") {}
};

class MemoryDisk : public Disk {
public:
    std::unique_ptr<File> open(const std::string &name) override;

    /** The power goes out after this many more writes and syncs. */
    void cut_after(uint64_t steps) { steps_left_ = steps; }
    /** What a real disk does when the power goes: whatever wasn't synced is kept, lost or half written, at random. */
    void lose_power(uint32_t seed);
    uint64_t steps() const { return steps_; }

    struct Write {
        uint64_t offset;
        std::vector<uint8_t> bytes;
        bool is_truncate = false;
    };
    struct Content {
        std::vector<uint8_t> now;      // what a program reads
        std::vector<uint8_t> safe;     // what's certain to survive
        std::vector<Write> uncertain;  // written since the last sync
    };
    std::map<std::string, Content> files;

    void step(); // counts one write or sync, and may cut the power

private:
    uint64_t steps_ = 0;
    uint64_t steps_left_ = UINT64_MAX;
};

#endif
