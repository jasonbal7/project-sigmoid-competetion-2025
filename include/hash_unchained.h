#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include <hashes.h>

//Unchained hash table (single partition): directory + dense adjacency buffer.
//Directory entry packs {end_offset, 16-bit bloom}. Tuples are stored contiguously
//by hash prefix (directory slot).
template <typename Key, typename Value>
class UnchainedHash {
    public:
        struct Bucket {
            Key key;
            Value second;
        };

        struct DirEntry {
            uint64_t raw;   //[end_offset(48 bits) | bloom(16 bits)] 
        };

    private:
        uint32_t prefix_bits;
        size_t dir_size;

        std::vector<DirEntry> directory;
        std::vector<Bucket> buckets;

        //build-only
        std::vector<Bucket> pending;               //buffer to store incoming tuples before sorting based on prefix
        std::vector<uint64_t> pending_hashes;        //store hashed for the rows in the pending buffer
        std::vector<uint32_t> counts;                //count of how many rows belong to each dir slot
        bool finalized = false;                      //whether sorting has been done

        inline size_t get_end_offset(uint64_t raw) const { return raw >> 16; }
        inline uint16_t bloom_from_raw(uint64_t raw) const { return uint16_t(raw & 0xFFFF); }
        inline uint64_t pack_dir(size_t end, uint16_t bloom) const { return (uint64_t(end) << 16) | uint64_t(bloom); }

        inline uint64_t hash_key(const Key& key) const {
            return static_cast<uint64_t>(fast_hash(key));
        }

        //take the 64-bit hash and extract the prefix and suffix
        inline uint32_t hash_prefix(uint64_t h) const {
            return uint32_t(h >> (64 - prefix_bits));
        }

        inline uint32_t hash_suffix(uint64_t h) const {
            return uint32_t(h);            //keep only lower 32 bits
        }

        inline uint16_t bloom_bits(uint32_t suffix) const
        {
            //4 disjoint 4-bit chunks -> 4 bits set in a 16-bit mask.
            uint16_t bits = 0;
            bits |= uint16_t(1u << (suffix & 0xF));
            bits |= uint16_t(1u << ((suffix >> 4) & 0xF));
            bits |= uint16_t(1u << ((suffix >> 8) & 0xF));
            bits |= uint16_t(1u << ((suffix >> 12) & 0xF));
            return bits;
        }

    public:
        explicit UnchainedHash(size_t expected) 
        {
            size_t target = expected / 8 + 1;           //select prefix target (divison by 8 better performance)
            prefix_bits = 0;
            while (prefix_bits < 31 && ((1ULL) << prefix_bits) < target) {
                ++prefix_bits;
            }
            if (prefix_bits == 0) prefix_bits = 1;
            if (prefix_bits > 31) prefix_bits = 31;         //2^32 entries max 
            
            dir_size = (1ULL) << prefix_bits;               //1ull represents 64-bit unsigned long long

            directory.resize(dir_size);
            counts.assign(dir_size, 0);             //iniatialize counts to zero
            pending.reserve(expected);              
            pending_hashes.reserve(expected);
        }

        //build phase
        void emplace(const Key& key, const Value& value) 
        {
            uint64_t h = hash_key(key);         
            uint32_t p = hash_prefix(h);            
            counts[p] += 1;
            pending.push_back(Bucket{key, value});
            pending_hashes.push_back(h);
        }

        void finalize() 
        {
            if (finalized) return;

            //1 prefix sums -> end offsets per directory slot
            size_t sum = 0;
            for (size_t i = 0; i < dir_size; ++i) {
                sum += counts[i];
                directory[i].raw = pack_dir(sum, 0);
            }

            //2 allocate adjacency buffer
            buckets.resize(sum);

            //3 initialize write positions from prefix sums
            std::vector<size_t> write_pos(dir_size, 0);
            for (size_t i = 1; i < dir_size; ++i) {
                write_pos[i] = get_end_offset(directory[i - 1].raw);   //each prefix writes into its own range
            }

            //4 scatter tuples + accumulate bloom filters
            std::vector<uint16_t> bloom(dir_size, 0);
            for (size_t i = 0; i < pending.size(); ++i) {
                uint64_t h = pending_hashes[i];
                uint32_t p = hash_prefix(h);
                uint32_t s = hash_suffix(h);

                size_t pos = write_pos[p]++;
                buckets[pos] = std::move(pending[i]);
                bloom[p] = uint16_t(bloom[p] | bloom_bits(s));
            }

            //5 write bloom once per slot (preserve end)
            for (size_t i = 0; i < dir_size; ++i) {
                size_t end = get_end_offset(directory[i].raw);
                directory[i].raw = pack_dir(end, bloom[i]);
            }

            pending.clear();
            pending_hashes.clear();
            counts.clear();
            finalized = true;
        }

        Bucket* end() { return nullptr; }

        Bucket* find(const Key& key) 
        {
            if (!finalized || dir_size == 0) return nullptr;

            uint64_t h = hash_key(key);
            uint32_t p = hash_prefix(h);
            uint32_t s = hash_suffix(h);

            uint64_t entry = directory[p].raw;
            uint16_t bloom = bloom_from_raw(entry);
            uint16_t mask  = bloom_bits(s);
            if ((bloom & mask) != mask) return nullptr;

            size_t end = get_end_offset(entry);
            size_t start = (p == 0) ? 0 : get_end_offset(directory[p - 1].raw);

            for (size_t i = start; i < end; ++i) {
                if (buckets[i].key == key) {
                    return &buckets[i];
                }
            }
            return nullptr;
        }

        //iterate all matches for a key without materializing a vector.
        //his lets you write hash_table.find(key, [&](const Bucket& b) { ... });
        //similar to the old it->second loop over all build indices.
        template <class Fn>         
        inline void for_each_match(const Key& key, Fn&& fn) const 
        {
            if (!finalized || dir_size == 0) return;

            uint64_t h = hash_key(key);
            uint32_t p = hash_prefix(h);
            uint32_t s = hash_suffix(h);

            uint64_t entry = directory[p].raw;
            uint16_t bloom = bloom_from_raw(entry);
            uint16_t mask  = bloom_bits(s);
            if ((bloom & mask) != mask) return;

            size_t end = get_end_offset(entry);
            size_t start = (p == 0) ? 0 : get_end_offset(directory[p - 1].raw);

            for (size_t i = start; i < end; ++i) {
                const auto& b = buckets[i];
                if (b.key == key) fn(b);
            }
        }

        // ===== Introspection helpers (used by tests) =====
        inline size_t get_slot(const Key& key) const
        {
            uint64_t h = hash_key(key);
            return static_cast<size_t>(hash_prefix(h));
        }

        inline size_t get_buffer_index(const Key& key) const
        {
            if (!finalized || dir_size == 0) return static_cast<size_t>(-1);

            uint64_t h = hash_key(key);
            uint32_t p = hash_prefix(h);
            uint32_t s = hash_suffix(h);

            uint64_t entry = directory[p].raw;
            uint16_t bloom = bloom_from_raw(entry);
            uint16_t mask  = bloom_bits(s);
            if ((bloom & mask) != mask) return static_cast<size_t>(-1);

            size_t end = get_end_offset(entry);
            size_t start = (p == 0) ? 0 : get_end_offset(directory[p - 1].raw);

            for (size_t i = start; i < end; ++i) {
                if (buckets[i].key == key) return i;
            }
            return static_cast<size_t>(-1);
        }

        inline uint16_t get_bloom(size_t slot) const
        {
            if (!finalized || slot >= dir_size) return 0;
            return bloom_from_raw(directory[slot].raw);
        }
};
