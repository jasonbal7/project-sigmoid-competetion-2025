#include <catch2/catch_test_macros.hpp>
#include <vector>
#include <thread>
#include <algorithm>
#include <cstdint>
#include <random>
#include <iostream>

#define private public 
#include "hash_parallel.h"
#undef private

using Key = int32_t;
using Value = int32_t;

/* ================== HELPERS ================== */

bool probe_hash_table(ParallelHash<Key, Value>& hash, Key key, Value expected_val) {
.
    auto* chain = hash.find_chain_start(key);
    
    if (!chain) return false;

    size_t len = hash.get_bucket_size(key);
    
    for(size_t i = 0; i < len; ++i) {
        if (chain[i].key == key && chain[i].val == expected_val) {
            return true;
        }
    }
    return false;
}

/* ================== TESTS ================== */

TEST_CASE("Zero Elements Safety", "[crash]") 
{
    ParallelHash<Key, Value> hash(0, 1);
    hash.finalize(); 
    REQUIRE(probe_hash_table(hash, 123, 456) == false);
}

TEST_CASE("Small Dataset Integration", "[integration]") 
{
    ParallelHash<Key, Value> hash(10, 1);
    hash.consume(0, 10, 100);
    hash.consume(0, 20, 200);
    hash.finalize();

    REQUIRE(probe_hash_table(hash, 10, 100) == true);
    REQUIRE(probe_hash_table(hash, 20, 200) == true);
    REQUIRE(probe_hash_table(hash, 30, 300) == false);
}

TEST_CASE("Parallel Execution & Integrity", "[stress]") 
{
    size_t num_threads = 4;
    size_t items_per_thread = 20000;
    size_t total_items = num_threads * items_per_thread;

    ParallelHash<Key, Value> hash(total_items, num_threads);

    std::vector<std::thread> threads;
    for(size_t t=0; t<num_threads; ++t) {
        threads.emplace_back([&, t]() {
            for(size_t i=0; i<items_per_thread; ++i) {
                Key k = static_cast<Key>((t * items_per_thread) + i);
                hash.consume(t, k, static_cast<Value>(i)); 
            }
        });
    }
    for(auto& t : threads) t.join();
    threads.clear();

    hash.finalize();

    std::atomic<size_t> found_count{0};
    for(size_t t=0; t<num_threads; ++t) {
        threads.emplace_back([&, t]() {
            for(size_t i=0; i<items_per_thread; ++i) {
                Key k = static_cast<Key>((t * items_per_thread) + i);
                if (probe_hash_table(hash, k, static_cast<Value>(i))) {
                    found_count++;
                }
            }
        });
    }
    for(auto& t : threads) t.join();

    REQUIRE(found_count == total_items);
}

TEST_CASE("Duplicates Handling", "[duplicates]") 
{
    ParallelHash<Key, Value> hash(100, 1);
    hash.consume(0, 50, 1);
    hash.consume(0, 50, 2);
    hash.consume(0, 50, 3);
    hash.finalize();

   
    auto* chain = hash.find_chain_start(50);
    size_t len = hash.get_bucket_size(50);
    
    REQUIRE(chain != nullptr);
    REQUIRE(len >= 3);

    int count_50 = 0;
    for(size_t i=0; i<len; ++i) {
        if (chain[i].key == 50) count_50++;
    }
    REQUIRE(count_50 == 3);
}