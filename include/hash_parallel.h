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

    struct DirEntry {
        uint64_t start_index; 
        uint64_t count;       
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

    std::vector<DirEntry> directory;
    std::vector<StoredTuple> tuple_storage; 
    bool finalized = false;
    size_t shift; 

public:
    explicit ParallelHash(size_t expected_rows, size_t n_threads) 
        : num_threads(n_threads) 
    {
        thread_data.resize(num_threads);
        size_t target_buckets = (expected_rows > 0 ? expected_rows : 1);
        
        size_t bits = 0;
        while (bits < 31 && ((1ULL << bits) < target_buckets)) ++bits;
        if (bits < 8) bits = 8; 
        
        shift = 32 - bits; 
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

        size_t dir_size = 1ULL << (32 - shift);
        directory.resize(dir_size);
        for(auto& e : directory) { e.start_index = 0; e.count = 0; }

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


    StoredTuple* find_chain_start(Key key) {
        if (tuple_storage.empty()) return nullptr;
        
        const uint32_t h32 = static_cast<uint32_t>(_mm_crc32_u64(0, static_cast<uint64_t>(key)));
        const uint64_t h = static_cast<uint64_t>(h32);
        size_t slot = h >> shift;
        
        if (slot >= directory.size()) return nullptr;
        if (directory[slot].count == 0) return nullptr;
        
        return &tuple_storage[directory[slot].start_index];
    }
    
    size_t get_bucket_size(Key key) {
        if (tuple_storage.empty()) return 0;
        
        const uint32_t h32 = static_cast<uint32_t>(_mm_crc32_u64(0, static_cast<uint64_t>(key)));
        const uint64_t h = static_cast<uint64_t>(h32);
        size_t slot = h >> shift;
        
        if (slot >= directory.size()) return 0;
        return directory[slot].count;
    }

    //returns chain start pointer and bucket size combined with ONE hash computation
    std::pair<StoredTuple*, size_t> find_entry(Key key) {
        if (tuple_storage.empty()) return {nullptr, 0};
        
        const uint32_t h32 = static_cast<uint32_t>(_mm_crc32_u64(0, static_cast<uint64_t>(key)));
        size_t slot = static_cast<uint64_t>(h32) >> shift;
        
        if (slot >= directory.size() || directory[slot].count == 0) return {nullptr, 0};
        
        return {&tuple_storage[directory[slot].start_index], directory[slot].count};
    }

private:
    void postProcessBuild(size_t partition, size_t global_start_offset) {
        size_t dir_len = directory.size();
        size_t slots_per_partition = dir_len / NUM_PARTITIONS;
        size_t start_slot = partition * slots_per_partition;
        
        // STEP 1: COUNT
        for (size_t t = 0; t < num_threads; ++t) {
            auto& p_buf = thread_data[t].partitions[partition];
            ChunkHeader* curr = p_buf.head;
            while (curr) {
                uint8_t* ptr = reinterpret_cast<uint8_t*>(curr) + sizeof(ChunkHeader);
                for (uint32_t i = 0; i < curr->count; ++i) {
                    StoredTuple* tuple = reinterpret_cast<StoredTuple*>(ptr);
                    size_t slot = tuple->hash >> shift;
                    directory[slot].count++;
                    ptr += sizeof(StoredTuple);
                }
                curr = curr->next;
            }
        }

        // STEP 2: OFFSETS
        size_t current_offset = global_start_offset;
        std::vector<size_t> write_offsets(slots_per_partition);

        for (size_t i = 0; i < slots_per_partition; ++i) {
            size_t slot = start_slot + i;
            directory[slot].start_index = current_offset; 
            write_offsets[i] = current_offset; 
            current_offset += directory[slot].count;
        }

        // STEP 3: WRITE
        for (size_t t = 0; t < num_threads; ++t) {
            auto& p_buf = thread_data[t].partitions[partition];
            ChunkHeader* curr = p_buf.head;
            while (curr) {
                uint8_t* ptr = reinterpret_cast<uint8_t*>(curr) + sizeof(ChunkHeader);
                for (uint32_t i = 0; i < curr->count; ++i) {
                    StoredTuple* src = reinterpret_cast<StoredTuple*>(ptr);
                    size_t slot = src->hash >> shift;
                    
                    size_t relative_slot = slot - start_slot;
                    size_t write_pos = write_offsets[relative_slot];
                    
                    tuple_storage[write_pos] = *src;
                    write_offsets[relative_slot]++;
                    
                    ptr += sizeof(StoredTuple);
                }
                curr = curr->next;
            }
        }
    }
};