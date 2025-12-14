#include <catch2/catch_test_macros.hpp>
#include <vector>
#include <string>
#include <algorithm>
#include <cstdint>
#include <hash_unchained.h>

// helper
static std::vector<size_t> vec(std::initializer_list<size_t> v)
{
    return std::vector<size_t>(v);
}

/* ================= BASIC ================= */

TEST_CASE("UnchainedHash basic insert, finalize and find", "[unchained]") 
{
    UnchainedHash<int, std::string> hash_table(8);

    hash_table.emplace(1, "one");
    hash_table.emplace(2, "two");
    hash_table.emplace(3, "three");

    hash_table.finalize();

    auto* bucket = hash_table.find(2);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == "two");
}

/* ================= MULTIPLE KEYS ================= */

TEST_CASE("UnchainedHash handles mudltiple inserts", "[unchained][multi]") 
{
    UnchainedHash<int, std::string> hash_table(64);

    for (int i = 0; i < 50; ++i)
        hash_table.emplace(i, "v" + std::to_string(i));

    hash_table.finalize();

    for (int i = 0; i < 50; ++i) {
        auto* bucket = hash_table.find(i);
        REQUIRE(bucket != nullptr);
        REQUIRE(bucket->second == "v" + std::to_string(i));
    }
}

/* ================= EMPTY ================= */

TEST_CASE("UnchainedHash find on empty table returns nullptr", "[unchained][edge]") 
{
    UnchainedHash<int, int> hash_table(8);
    hash_table.finalize();

    REQUIRE(hash_table.find(10) == nullptr);
}

/* ================= SINGLE ELEMENT ================= */

TEST_CASE("UnchainedHash single element insert/find", "[unchained][edge]") 
{
    UnchainedHash<int, std::string> hash_table(1);

    hash_table.emplace(42, "answer");
    hash_table.finalize();

    auto* bucket = hash_table.find(42);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == "answer");
}

/* ================= VECTOR VALUE ================= */

TEST_CASE("UnchainedHash<int, vector<size_t>> insert/find", "[unchained][vector]") 
{
    UnchainedHash<int, std::vector<size_t>> hash_table(16);

    hash_table.emplace(5,  vec({0}));
    hash_table.emplace(12, vec({1}));
    hash_table.emplace(6,  vec({2}));
    hash_table.emplace(1,  vec({3}));

    hash_table.finalize();

    auto* b1 = hash_table.find(5);
    REQUIRE(b1 != nullptr);
    REQUIRE(b1->second == vec({0}));

    auto* b2 = hash_table.find(12);
    REQUIRE(b2 != nullptr);
    REQUIRE(b2->second == vec({1}));
}

/* ================= INT32 ================= */

TEST_CASE("UnchainedHash<int32_t, vector<size_t>> works", "[unchained][int32]") 
{
    UnchainedHash<int32_t, std::vector<size_t>> hash_table(8);

    hash_table.emplace(10, vec({1,2,3}));
    hash_table.emplace(20, vec({4,5}));
    hash_table.emplace(30, vec({6}));

    hash_table.finalize();

    auto* bucket = hash_table.find(20);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == vec({4,5}));
}

/* ================= INT64 ================= */

TEST_CASE("UnchainedHash<int64_t, vector<size_t>> works", "[unchained][int64]") 
{
    UnchainedHash<int64_t, std::vector<size_t>> hash_table(8);

    hash_table.emplace(10000000000LL, vec({10}));
    hash_table.finalize();

    auto* bucket = hash_table.find(10000000000LL);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == vec({10}));
}

/* ================= DOUBLE ================= */

TEST_CASE("UnchainedHash<double, vector<size_t>> works", "[unchained][fp64]") 
{
    UnchainedHash<double, std::vector<size_t>> hash_table(8);

    hash_table.emplace(3.14, vec({1}));
    hash_table.emplace(2.71, vec({2}));
    hash_table.emplace(1.41, vec({3}));

    hash_table.finalize();

    auto* bucket = hash_table.find(2.71);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == vec({2}));
}

/* ================= STRING ================= */

TEST_CASE("UnchainedHash<string, vector<size_t>> works", "[unchained][varchar]") 
{
    UnchainedHash<std::string, std::vector<size_t>> hash_table(8);

    hash_table.emplace("apple",  vec({1,2}));
    hash_table.emplace("banana", vec({3}));
    hash_table.emplace("cherry", vec({4,5}));

    hash_table.finalize();

    auto* bucket = hash_table.find("banana");
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == vec({3}));
}

/* ================= INSERT ORDER ================= */

TEST_CASE("UnchainedHash insertion order does not affect lookup", "[unchained][order]") 
{
    UnchainedHash<int, int> h1(16);
    UnchainedHash<int, int> h2(16);

    std::vector<int> keys = {10, 5, 22, 7, 15};

    for (int k : keys)
        h1.emplace(k, k * 10);

    std::reverse(keys.begin(), keys.end());
    for (int k : keys)
        h2.emplace(k, k * 10);

    h1.finalize();
    h2.finalize();

    for (int k : {10,5,22,7,15}) {
        auto* b1 = h1.find(k);
        auto* b2 = h2.find(k);
        REQUIRE(b1 != nullptr);
        REQUIRE(b2 != nullptr);
        REQUIRE(b1->second == b2->second);
    }
}
static uint16_t bloom_mask(uint64_t h) {
    return static_cast<uint16_t>(1u << (h & 15));
}

TEST_CASE("UnchainedHash: slots, blooms and collisions") {
    using Key   = int32_t;
    using Value = std::vector<size_t>;

    // Choose expected so we get a reasonable dir_size
    UnchainedHash<Key, Value> h(64);

    // We will search for keys by brute force to build the patterns we need.
    // Note: fast_hash is declared in hashes.h and used inside UnchainedHash.

    // 1) Find two different keys that map to the same directory slot
    Key k_same_slot1 = 0;
    Key k_same_slot2 = 0;

    bool found_same_slot = false;
    for (int32_t a = 1; a < 100000 && !found_same_slot; ++a) {
        size_t slot_a = h.get_slot(a);
        for (int32_t b = a + 1; b < 100000; ++b) {
            if (h.get_slot(b) == slot_a) {
                k_same_slot1 = a;
                k_same_slot2 = b;
                found_same_slot = true;
                break;
            }
        }
    }
    REQUIRE(found_same_slot);

    // 2) Find two different keys in the same slot with the SAME bloom bit
    Key k_same_bloom1 = 0;
    Key k_same_bloom2 = 0;
    bool found_same_bloom = false;
    for (int32_t a = 1; a < 100000 && !found_same_bloom; ++a) {
        size_t slot_a = h.get_slot(a);
        uint16_t mask_a = bloom_mask(fast_hash(a));
        for (int32_t b = a + 1; b < 100000; ++b) {
            if (h.get_slot(b) != slot_a) continue;
            uint16_t mask_b = bloom_mask(fast_hash(b));
            if (mask_a == mask_b) {
                k_same_bloom1 = a;
                k_same_bloom2 = b;
                found_same_bloom = true;
                break;
            }
        }
    }
    REQUIRE(found_same_bloom);

    // 3) Find two keys with different slots and different bloom bits
    Key k_diff_slot1 = 0;
    Key k_diff_slot2 = 0;
    bool found_diff_slot = false;
    for (int32_t a = 1; a < 100000 && !found_diff_slot; ++a) {
        size_t slot_a = h.get_slot(a);
        uint16_t mask_a = bloom_mask(fast_hash(a));
        for (int32_t b = a + 1; b < 100000; ++b) {
            size_t slot_b = h.get_slot(b);
            if (slot_b == slot_a) continue;
            uint16_t mask_b = bloom_mask(fast_hash(b));
            if (mask_a != mask_b) {
                k_diff_slot1 = a;
                k_diff_slot2 = b;
                found_diff_slot = true;
                break;
            }
        }
    }
    REQUIRE(found_diff_slot);

    // Build hash table with all these keys
    h.emplace(k_same_slot1,   Value{1});
    h.emplace(k_same_slot2,   Value{2});
    h.emplace(k_same_bloom1,  Value{3});
    h.emplace(k_same_bloom2,  Value{4});
    h.emplace(k_diff_slot1,   Value{5});
    h.emplace(k_diff_slot2,   Value{6});
    h.finalize();

    // Now verify properties:

    // a) same-slot keys really share the same directory slot and are findable
    size_t slot1 = h.get_slot(k_same_slot1);
    size_t slot2 = h.get_slot(k_same_slot2);
    REQUIRE(slot1 == slot2);

    size_t idx1 = h.get_buffer_index(k_same_slot1);
    size_t idx2 = h.get_buffer_index(k_same_slot2);
    REQUIRE(idx1 != static_cast<size_t>(-1));
    REQUIRE(idx2 != static_cast<size_t>(-1));
    REQUIRE(idx1 != idx2);

    // b) same-bloom keys share same slot and same bloom bit
    size_t sb1 = h.get_slot(k_same_bloom1);
    size_t sb2 = h.get_slot(k_same_bloom2);
    REQUIRE(sb1 == sb2);

    uint16_t bloom_slot = h.get_bloom(sb1);
    uint16_t bit1 = bloom_mask(fast_hash(k_same_bloom1));
    uint16_t bit2 = bloom_mask(fast_hash(k_same_bloom2));
    REQUIRE(bit1 == bit2);
    REQUIRE((bloom_slot & bit1) != 0);

    size_t ib1 = h.get_buffer_index(k_same_bloom1);
    size_t ib2 = h.get_buffer_index(k_same_bloom2);
    REQUIRE(ib1 != static_cast<size_t>(-1));
    REQUIRE(ib2 != static_cast<size_t>(-1));

    // c) different-slot / different-bloom keys
    size_t ds1 = h.get_slot(k_diff_slot1);
    size_t ds2 = h.get_slot(k_diff_slot2);
    REQUIRE(ds1 != ds2);

    uint16_t db1 = bloom_mask(fast_hash(k_diff_slot1));
    uint16_t db2 = bloom_mask(fast_hash(k_diff_slot2));
    REQUIRE(db1 != db2);

    uint16_t bloom_ds1 = h.get_bloom(ds1);
    uint16_t bloom_ds2 = h.get_bloom(ds2);
    REQUIRE((bloom_ds1 & db1) != 0);
    REQUIRE((bloom_ds2 & db2) != 0);

    size_t id1 = h.get_buffer_index(k_diff_slot1);
    size_t id2 = h.get_buffer_index(k_diff_slot2);
    REQUIRE(id1 != static_cast<size_t>(-1));
    REQUIRE(id2 != static_cast<size_t>(-1));
}