#include "disk.h"

#include <algorithm>
#include <cstring>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif !defined(__wasi__)
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

/* ---------- Real files ---------- */

namespace {

[[maybe_unused]] DatabaseError failed(const std::string &what, const std::string &name, const std::string &why) {
    return DatabaseError("Can't " + what + " " + name + ": " + why);
}

#if defined(_WIN32)

class RealFile : public File {
public:
    explicit RealFile(const std::string &name) : name_(name) {
        // Sharing nothing means that no other program can open it too
        handle_ = CreateFileA(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            throw failed("open", name_, GetLastError() == ERROR_SHARING_VIOLATION ? "another program has it open" : reason());
        }
    }
    ~RealFile() override { CloseHandle(handle_); }

    uint64_t size() override {
        LARGE_INTEGER n;
        if (!GetFileSizeEx(handle_, &n)) throw failed("read", name_, reason());
        return static_cast<uint64_t>(n.QuadPart);
    }
    size_t read(uint64_t offset, void *to, size_t count) override {
        OVERLAPPED at = place(offset);
        DWORD got = 0;
        if (!ReadFile(handle_, to, static_cast<DWORD>(count), &got, &at) && GetLastError() != ERROR_HANDLE_EOF) throw failed("read", name_, reason());
        return got;
    }
    void write(uint64_t offset, const void *from, size_t count) override {
        OVERLAPPED at = place(offset);
        DWORD done = 0;
        if (!WriteFile(handle_, from, static_cast<DWORD>(count), &done, &at) || done != count) throw failed("write to", name_, reason());
    }
    void sync() override {
        if (!FlushFileBuffers(handle_)) throw failed("save", name_, reason());
    }
    void truncate(uint64_t size) override {
        LARGE_INTEGER to;
        to.QuadPart = static_cast<LONGLONG>(size);
        if (!SetFilePointerEx(handle_, to, nullptr, FILE_BEGIN) || !SetEndOfFile(handle_)) throw failed("shorten", name_, reason());
    }

private:
    static OVERLAPPED place(uint64_t offset) {
        OVERLAPPED at{};
        at.Offset = static_cast<DWORD>(offset);
        at.OffsetHigh = static_cast<DWORD>(offset >> 32);
        return at;
    }
    static std::string reason() { return "Windows error " + std::to_string(GetLastError()); }

    std::string name_;
    HANDLE handle_;
};

#elif !defined(__wasi__)

class RealFile : public File {
public:
    explicit RealFile(const std::string &name) : name_(name) {
        fd_ = ::open(name.c_str(), O_RDWR | O_CREAT, 0644);
        if (fd_ < 0) throw failed("open", name_, std::strerror(errno));
        if (flock(fd_, LOCK_EX | LOCK_NB) != 0) {
            ::close(fd_);
            throw failed("open", name_, "another program has it open");
        }
        // A new file is only safe once the folder that lists it is safe too
        const size_t slash = name.rfind('/');
        const std::string folder = slash == std::string::npos ? "." : name.substr(0, slash + 1);
        const int f = ::open(folder.c_str(), O_RDONLY);
        if (f >= 0) {
            (void)fsync(f);
            ::close(f);
        }
    }
    ~RealFile() override { ::close(fd_); }

    uint64_t size() override {
        struct stat info;
        if (fstat(fd_, &info) != 0) throw failed("read", name_, std::strerror(errno));
        return static_cast<uint64_t>(info.st_size);
    }
    size_t read(uint64_t offset, void *to, size_t count) override {
        size_t done = 0;
        while (done < count) {
            const ssize_t n = pread(fd_, static_cast<char *>(to) + done, count - done, static_cast<off_t>(offset + done));
            if (n < 0 && errno == EINTR) continue;
            if (n < 0) throw failed("read", name_, std::strerror(errno));
            if (n == 0) break;
            done += static_cast<size_t>(n);
        }
        return done;
    }
    void write(uint64_t offset, const void *from, size_t count) override {
        size_t done = 0;
        while (done < count) {
            const ssize_t n = pwrite(fd_, static_cast<const char *>(from) + done, count - done, static_cast<off_t>(offset + done));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) throw failed("write to", name_, std::strerror(errno));
            done += static_cast<size_t>(n);
        }
    }
    void sync() override {
#if defined(__APPLE__)
        if (fcntl(fd_, F_FULLFSYNC) == 0) return; // on a Mac, fsync alone leaves data in the disk's own memory
#endif
        if (fsync(fd_) != 0) throw failed("save", name_, std::strerror(errno));
    }
    void truncate(uint64_t size) override {
        if (ftruncate(fd_, static_cast<off_t>(size)) != 0) throw failed("shorten", name_, std::strerror(errno));
    }

private:
    std::string name_;
    int fd_;
};

#endif

} // namespace

std::unique_ptr<File> RealDisk::open(const std::string &name) {
#if defined(__wasi__)
    throw DatabaseError("There are no real files here: " + name);
#else
    return std::make_unique<RealFile>(name);
#endif
}

/* ---------- Files in memory, with a power switch ---------- */

namespace {

void put(std::vector<uint8_t> &to, const MemoryDisk::Write &w) {
    if (w.is_truncate) {
        to.resize(w.offset);
        return;
    }
    if (to.size() < w.offset + w.bytes.size()) to.resize(w.offset + w.bytes.size());
    std::copy(w.bytes.begin(), w.bytes.end(), to.begin() + static_cast<std::ptrdiff_t>(w.offset));
}

class MemoryFile : public File {
public:
    MemoryFile(MemoryDisk &disk, const std::string &name) : disk_(disk), content_(disk.files[name]) {}

    uint64_t size() override { return content_.now.size(); }
    size_t read(uint64_t offset, void *to, size_t count) override {
        if (offset >= content_.now.size()) return 0;
        const size_t n = std::min<uint64_t>(count, content_.now.size() - offset);
        std::memcpy(to, content_.now.data() + offset, n);
        return n;
    }
    void write(uint64_t offset, const void *from, size_t count) override {
        const auto *b = static_cast<const uint8_t *>(from);
        change({offset, std::vector<uint8_t>(b, b + count), false});
    }
    void truncate(uint64_t size) override { change({size, {}, true}); }
    void sync() override {
        disk_.step();
        for (const auto &w : content_.uncertain) put(content_.safe, w);
        content_.uncertain.clear();
    }

private:
    void change(MemoryDisk::Write w) {
        put(content_.now, w);
        content_.uncertain.push_back(std::move(w));
        disk_.step(); // the power can go while this is on its way, so it already counts as uncertain
    }

    MemoryDisk &disk_;
    MemoryDisk::Content &content_;
};

} // namespace

std::unique_ptr<File> MemoryDisk::open(const std::string &name) { return std::make_unique<MemoryFile>(*this, name); }

void MemoryDisk::step() {
    steps_++;
    if (steps_left_ == 0) throw PowerCut();
    if (steps_left_ != UINT64_MAX) steps_left_--;
}

void MemoryDisk::lose_power(uint32_t seed) {
    constexpr size_t SECTOR = 512; // a disk writes this much in one go, and no more
    std::mt19937 random(seed);
    for (auto &[name, file] : files) {
        for (const auto &w : file.uncertain) {
            const uint32_t luck = random() % 4;
            if (luck == 0) continue;          // never arrived
            if (luck < 3 || w.is_truncate) {  // arrived whole
                put(file.safe, w);
                continue;
            }
            for (size_t at = 0; at < w.bytes.size();) { // arrived in part
                const size_t n = std::min<uint64_t>(w.bytes.size() - at, SECTOR - (w.offset + at) % SECTOR);
                if (random() % 2) put(file.safe, {w.offset + at, std::vector<uint8_t>(w.bytes.begin() + static_cast<std::ptrdiff_t>(at), w.bytes.begin() + static_cast<std::ptrdiff_t>(at + n)), false});
                at += n;
            }
        }
        file.uncertain.clear();
        file.now = file.safe;
    }
    steps_left_ = UINT64_MAX;
}
