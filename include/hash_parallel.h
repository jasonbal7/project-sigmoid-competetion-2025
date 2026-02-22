#pragma once
#include <vector>
#include <cstdint>
#include <mutex>
#include <atomic>
#include <cmath>
#include <cstring>
#include <array>
#include <iostream>
#include <algorithm>
#include <memory>
#include <hashes.h> 
#include <nmmintrin.h>
#include <thread> 

constexpr size_t NUM_PARTITIONS = 256;      
constexpr size_t PARTITION_SHIFT = 32 - 8;  
constexpr size_t LARGE_CHUNK_SIZE = 2 * 1024 * 1024; 
constexpr size_t SMALL_CHUNK_SIZE = 64 * 1024;       

struct ChunkHeader {
    ChunkHeader* next = nullptr;
    uint32_t count = 0;
};

template <typename Key, typename Value>
class ParallelHash {
public:
    struct StoredTuple {
        uint64_t hash; 
        Key key;
        Value val;
    };

private:
    struct ThreadLocalData {
        // --- PER-THREAD MEMORY MANAGEMENT (NO MUTEX) ---
        // Each thread keeps its own pointers to the large chunks it requested.
        std::vector<void*> allocated_chunks; 
        
        uint8_t* l2_cursor = nullptr;
        uint8_t* l2_end = nullptr;

        struct PartitionBuffer {
            ChunkHeader* head = nullptr;
            ChunkHeader* tail = nullptr;
            uint8_t* cursor = nullptr;
            uint8_t* end = nullptr;
            size_t total_count = 0;
        };
        std::array<PartitionBuffer, NUM_PARTITIONS> partitions;
    };

    std::vector<ThreadLocalData> thread_data; 
    size_t num_threads;

    // Packed directory: each entry is [end_offset(48 bits) | per-slot bloom(16 bits)]
    // After finalize, end_offset is the exclusive end index of tuples for this slot.
    // Start index = previous slot's end_offset (or 0 for slot 0).
    // This matches the unchained hash table paper design.
    std::vector<uint64_t> directory;
    size_t directory_size{0};

    std::vector<StoredTuple> tuple_storage; 
    bool finalized = false;
    size_t shift; 

    // Global bloom filter - 64KB for fast coarse pre-filter before directory access
    static constexpr size_t BLOOM_BITS = 1 << 19;  // 512K bits = 64KB
    static constexpr size_t BLOOM_MASK = BLOOM_BITS - 1;
    static constexpr size_t BLOOM_WORDS = BLOOM_BITS / 64;
    std::unique_ptr<std::atomic<uint64_t>[]> bloom_;

    // Per-slot bloom tag: 4 bits set from 4 disjoint 4-bit chunks of hash suffix
    // Matches the unchained hash table paper: computeTag(hash)
    static inline uint16_t bloom_tag(uint32_t suffix) {
        uint16_t bits = 0;
        bits |= uint16_t(1u << (suffix & 0xF));
        bits |= uint16_t(1u << ((suffix >> 4) & 0xF));
        bits |= uint16_t(1u << ((suffix >> 8) & 0xF));
        bits |= uint16_t(1u << ((suffix >> 12) & 0xF));
        return bits;
    }

public:
    explicit ParallelHash(size_t expected_rows, size_t n_threads) 
        : num_threads(n_threads), bloom_(new std::atomic<uint64_t>[BLOOM_WORDS])
    {
        std::memset(bloom_.get(), 0, BLOOM_WORDS * sizeof(std::atomic<uint64_t>));
        thread_data.resize(num_threads);
        size_t target_buckets = (expected_rows > 0 ? expected_rows : 1);
        
        size_t bits = 0;
        while (bits < 31 && ((1ULL << bits) < target_buckets)) ++bits;
        if (bits < 8) bits = 8; 
        
        shift = 32 - bits; 
        directory_size = 1ULL << bits;
    }

    // Destructor: frees all memory from ALL threads
    ~ParallelHash() {
        for(auto& td : thread_data) {
            for(void* ptr : td.allocated_chunks) {
                std::free(ptr);
            }
        }
    }

    void consume(size_t thread_id, Key key, Value val) {
        // CRC32 produces a 32-bit hash; keep it explicitly 32-bit to avoid relying on upper bits.
        const uint32_t h32 = static_cast<uint32_t>(_mm_crc32_u64(0, static_cast<uint64_t>(key)));
        const uint64_t h = static_cast<uint64_t>(h32);
        const size_t part_idx = static_cast<size_t>(h32 >> PARTITION_SHIFT);

        // Global bloom filter (atomic for multi-thread safety)
        uint32_t gbit1 = h32 & BLOOM_MASK;
        uint32_t gbit2 = (h32 >> 13) & BLOOM_MASK;
        bloom_[gbit1 >> 6].fetch_or(1ULL << (gbit1 & 63), std::memory_order_relaxed);
        bloom_[gbit2 >> 6].fetch_or(1ULL << (gbit2 & 63), std::memory_order_relaxed);

        auto& t_data = thread_data[thread_id];
        auto& p_buf = t_data.partitions[part_idx];

        if (!p_buf.cursor || p_buf.cursor + sizeof(StoredTuple) > p_buf.end) {
            if (!t_data.l2_cursor || t_data.l2_cursor + SMALL_CHUNK_SIZE > t_data.l2_end) {
                // Lock-free allocation (local vector)
                void* ptr = std::malloc(LARGE_CHUNK_SIZE);
                if (!ptr) throw std::bad_alloc();
                t_data.allocated_chunks.push_back(ptr);
                
                t_data.l2_cursor = static_cast<uint8_t*>(ptr);
                t_data.l2_end = t_data.l2_cursor + LARGE_CHUNK_SIZE;
            }
            uint8_t* raw_small = t_data.l2_cursor;
            t_data.l2_cursor += SMALL_CHUNK_SIZE;

            ChunkHeader* new_chunk = reinterpret_cast<ChunkHeader*>(raw_small);
            new_chunk->next = nullptr;
            new_chunk->count = 0;

            if (p_buf.tail) p_buf.tail->next = new_chunk;
            else p_buf.head = new_chunk;
            p_buf.tail = new_chunk;

            p_buf.cursor = raw_small + sizeof(ChunkHeader);
            p_buf.end = raw_small + SMALL_CHUNK_SIZE;
        }

        StoredTuple* slot = reinterpret_cast<StoredTuple*>(p_buf.cursor);
        slot->hash = h;
        slot->key = std::move(key);
        slot->val = std::move(val);

        p_buf.cursor += sizeof(StoredTuple);
        p_buf.tail->count++;     
        p_buf.total_count++;     
    }

    void finalize() {
        if (finalized) return;

        directory.assign(directory_size, 0);  // zero-initialized packed entries

        std::vector<size_t> partition_offsets(NUM_PARTITIONS + 1, 0);
        size_t total_tuples = 0;

        for (size_t p = 0; p < NUM_PARTITIONS; ++p) {
            partition_offsets[p] = total_tuples;
            for (size_t t = 0; t < num_threads; ++t) {
                total_tuples += thread_data[t].partitions[p].total_count;
            }
        }
        partition_offsets[NUM_PARTITIONS] = total_tuples;
        tuple_storage.resize(total_tuples);

        std::vector<std::thread> threads;
        
        auto worker = [&](size_t start_p, size_t end_p) {
            for (size_t p = start_p; p < end_p; ++p) {
                postProcessBuild(p, partition_offsets[p]);
            }
        };

        if (num_threads == 1) {
            worker(0, NUM_PARTITIONS);
        } else {
            size_t parts_per_thread = (NUM_PARTITIONS + num_threads - 1) / num_threads;
            for (size_t t = 0; t < num_threads; ++t) {
                size_t start = t * parts_per_thread;
                size_t end = std::min(start + parts_per_thread, NUM_PARTITIONS);
                if (start < end) threads.emplace_back(worker, start, end);
            }
            for (auto& t : threads) t.join();
        }

        finalized = true;
    }

    // Combined probe: global bloom -> directory lookup -> per-slot bloom -> return chain
    // Single hash computation for all checks.
    std::pair<StoredTuple*, size_t> find_entry(Key key) {
        if (tuple_storage.empty()) return {nullptr, 0};
        
        const uint32_t h32 = static_cast<uint32_t>(_mm_crc32_u64(0, static_cast<uint64_t>(key)));
        
        // 1) Global bloom filter check (coarse pre-filter)
        uint32_t gbit1 = h32 & BLOOM_MASK;
        uint32_t gbit2 = (h32 >> 13) & BLOOM_MASK;
        if (!(bloom_[gbit1 >> 6].load(std::memory_order_relaxed) & (1ULL << (gbit1 & 63))) ||
            !(bloom_[gbit2 >> 6].load(std::memory_order_relaxed) & (1ULL << (gbit2 & 63))))
            return {nullptr, 0};
        
        // 2) Directory lookup
        size_t slot = static_cast<uint64_t>(h32) >> shift;
        if (slot >= directory_size) return {nullptr, 0};
        
        uint64_t entry = directory[slot];
        
        // 3) Per-slot bloom filter check (16-bit, 4 bits set per key)
        uint16_t bloom = static_cast<uint16_t>(entry & 0xFFFF);
        uint16_t mask = bloom_tag(h32);
        if ((bloom & mask) != mask) return {nullptr, 0};
        
        // 4) Get tuple range: [start, end)
        size_t end_off = entry >> 16;
        size_t start_off = (slot == 0) ? 0 : (directory[slot - 1] >> 16);
        
        if (start_off >= end_off) return {nullptr, 0};
        
        return {&tuple_storage[start_off], end_off - start_off};
    }

    // Standalone global bloom check for backward compatibility
    bool bloom_check(Key key) const {
        const uint32_t h32 = static_cast<uint32_t>(_mm_crc32_u64(0, static_cast<uint64_t>(key)));
        uint32_t bit1 = h32 & BLOOM_MASK;
        uint32_t bit2 = (h32 >> 13) & BLOOM_MASK;
        return (bloom_[bit1 >> 6].load(std::memory_order_relaxed) & (1ULL << (bit1 & 63))) &&
               (bloom_[bit2 >> 6].load(std::memory_order_relaxed) & (1ULL << (bit2 & 63)));
    }

private:
    // Paper-style postProcessBuild: count + bloom accumulation, prefix sum, copy with cursor advance
    void postProcessBuild(size_t partition, size_t global_start_offset) {
        size_t slots_per_partition = directory_size / NUM_PARTITIONS;
        size_t start_slot = partition * slots_per_partition;
        
        // STEP 1: COUNT + accumulate per-slot bloom filter
        // Upper 48 bits: tuple count, Lower 16 bits: bloom filter
        // Matches paper: directory[slot] += sizeof(T) << 16; directory[slot] |= computeTag(hash)
        for (size_t t = 0; t < num_threads; ++t) {
            auto& p_buf = thread_data[t].partitions[partition];
            ChunkHeader* curr = p_buf.head;
            while (curr) {
                uint8_t* ptr = reinterpret_cast<uint8_t*>(curr) + sizeof(ChunkHeader);
                for (uint32_t i = 0; i < curr->count; ++i) {
                    StoredTuple* tuple = reinterpret_cast<StoredTuple*>(ptr);
                    size_t slot = tuple->hash >> shift;
                    uint32_t suffix = static_cast<uint32_t>(tuple->hash);
                    directory[slot] += (1ULL << 16);        // count in upper 48 bits
                    directory[slot] |= bloom_tag(suffix);   // bloom in lower 16 bits
                    ptr += sizeof(StoredTuple);
                }
                curr = curr->next;
            }
        }

        // STEP 2: PREFIX SUM - convert counts to start offsets, preserve bloom
        // Matches paper: directory[i] = (cur << 16) | ((u16)directory[i])
        size_t cur = global_start_offset;
        for (size_t i = 0; i < slots_per_partition; ++i) {
            size_t slot = start_slot + i;
            size_t count = directory[slot] >> 16;
            uint16_t bloom = static_cast<uint16_t>(directory[slot] & 0xFFFF);
            directory[slot] = (static_cast<uint64_t>(cur) << 16) | bloom;
            cur += count;
        }

        // STEP 3: COPY tuples to final storage, advance write position in directory
        // Matches paper: *target = tuple; directory[slot] += sizeof(T) << 16
        // After this step, directory[slot] >> 16 == end offset for each slot
        for (size_t t = 0; t < num_threads; ++t) {
            auto& p_buf = thread_data[t].partitions[partition];
            ChunkHeader* curr = p_buf.head;
            while (curr) {
                uint8_t* ptr = reinterpret_cast<uint8_t*>(curr) + sizeof(ChunkHeader);
                for (uint32_t i = 0; i < curr->count; ++i) {
                    StoredTuple* src = reinterpret_cast<StoredTuple*>(ptr);
                    size_t slot = src->hash >> shift;
                    size_t write_pos = directory[slot] >> 16;
                    tuple_storage[write_pos] = *src;
                    directory[slot] += (1ULL << 16);  // advance cursor, bloom bits unchanged
                    ptr += sizeof(StoredTuple);
                }
                curr = curr->next;
            }
        }
    }
};
