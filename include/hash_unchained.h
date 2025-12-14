#pragma once
#include <vector>
#include <cstdint>
#include <hashes.h>
#include <algorithm> // add

template <typename Key, typename Value>
class UnchainedHash {
public:
    struct Bucket {
        Key key;
        Value second;
    };

    struct DirEntry {
        uint64_t raw;   // [ end_offset | bloom (16bit) ]
    };

private:
    size_t shift;
    size_t dir_size;

    std::vector<DirEntry> directory;
    std::vector<Bucket> buffer;

    // build-only
    std::vector<std::vector<Bucket>> temp_buckets;
    bool finalized = false;

    static inline uint16_t bloom_bit(uint64_t h) {
        return 1u << (h & 15);
    }

    static inline bool couldContain(uint16_t bloom, uint64_t h) {
        return bloom & bloom_bit(h);
    }

public:
    explicit UnchainedHash(size_t expected) {
        size_t target = expected / 2 + 1; // 8 BECAUSE FASTER FROM EXPERIMENTS

        size_t bits = 0;
        // avoid shifting by >= 64; clamp at 63
        while (bits < 63 && ((1ULL << bits) < target)) ++bits;
        if (bits == 0) bits = 1;           // ensure at least 1 bucket bit
        // if target is huge, bits already capped at 63

        shift = 64 - bits;                  // 1..63
        dir_size = 1ULL << bits;            // >= 2

        temp_buckets.resize(dir_size);
    }

    /* ================= BUILD ================= */

    void emplace(const Key& key, const Value& value) {
        uint64_t h = fast_hash(key);
        size_t slot = h >> shift;
        temp_buckets[slot].push_back(Bucket{std::move(key), std::move(value)});
    }
    /* ================= FINALIZE ================= */

    void finalize() {
        directory.resize(dir_size);
        buffer.reserve(total_size());

        uint64_t offset = 0;

        for (size_t i = 0; i < dir_size; ++i) {
            uint16_t bloom = 0;

            for (auto& b : temp_buckets[i]) {
                bloom |= bloom_bit(fast_hash(b.key));
                buffer.push_back(std::move(b));
            }

            offset += temp_buckets[i].size();
            directory[i].raw = (offset << 16) | bloom;
        }

        temp_buckets.clear();
        finalized = true;
    }

    /* ================= PROBE ================= */

    Bucket* find(const Key& key) {
        uint64_t h = fast_hash(key);
        size_t slot = h >> shift;

        // If not finalized, search only in temp_buckets
        if (!finalized || dir_size == 0) {
            if (slot >= temp_buckets.size())
                return nullptr;

            auto& vec = temp_buckets[slot];
            for (auto& b : vec) {
                if (b.key == key)
                    return &b;
            }
            return nullptr;
        }

        // Normal finalized-path lookup
        uint64_t entry = directory[slot].raw;
        uint16_t bloom = entry & 0xFFFF;

        if (!couldContain(bloom, h))
            return nullptr;

        size_t start = (slot == 0) ? 0 : (directory[slot - 1].raw >> 16);
        size_t end   = entry >> 16;

        for (size_t i = start; i < end; ++i) {
            if (buffer[i].key == key)
                return &buffer[i];
        }

        return nullptr;
    }

    Bucket* end() { return nullptr; }

private:
    size_t total_size() const {
        size_t s = 0;
        for (auto& b : temp_buckets) s += b.size();
        return s;
    }


    public:
        // 1) Return directory slot for a key
        size_t get_slot(const Key& key) const {
            uint64_t h = fast_hash(key);
            return (dir_size == 0) ? 0 : (h >> shift);
        }

        // 2) Return buffer index for a key, or (size_t)-1 if not found
        size_t get_buffer_index(const Key& key) const {
            if (!finalized || dir_size == 0)
                return static_cast<size_t>(-1);

            uint64_t h = fast_hash(key);
            size_t slot = h >> shift;
            if (slot >= dir_size)
                return static_cast<size_t>(-1);

            uint64_t entry = directory[slot].raw;
            uint16_t bloom = entry & 0xFFFF;

            if (!couldContain(bloom, h))
                return static_cast<size_t>(-1);

            size_t start = (slot == 0) ? 0 : (directory[slot - 1].raw >> 16);
            size_t end   = entry >> 16;

            for (size_t i = start; i < end; ++i) {
                if (buffer[i].key == key)
                    return i;
            }
            return static_cast<size_t>(-1);
        }

        // 3) Return bloom filter of a slot
        uint16_t get_bloom(size_t slot) const {
            if (!finalized || slot >= dir_size)
                return 0;
            return static_cast<uint16_t>(directory[slot].raw & 0xFFFF);
        }
        
};
