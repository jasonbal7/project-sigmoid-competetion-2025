#include <catch2/catch_test_macros.hpp>
#include <table.h>
#include <plan.h>
#include <hash_cuckoo.h>


static std::vector<size_t> vec(std::initializer_list<size_t> v)     //helper function to create vectors
{
    return std::vector<size_t>(v); 
}


TEST_CASE("CuckooHash basic insert and find", "[cuckoo]") 
{
    CuckooHash<int, std::string> hash_table;

    hash_table.emplace(1, "one");
    hash_table.emplace(2, "two");
    hash_table.emplace(3, "three");

    auto* bucket = hash_table.find(2);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == "two");
}

TEST_CASE("CuckooHash rehashes correctly", "[cuckoo]") 
{
    CuckooHash<int, std::string> hash_table(4); 
    for (int i = 0; i < 50; ++i)
        hash_table.emplace(i, "v" + std::to_string(i));

    for (int i = 0; i < 50; ++i) {
        auto* bucket = hash_table.find(i);
        REQUIRE(bucket != nullptr);
        REQUIRE(bucket->second == "v" + std::to_string(i));
    }
}

TEST_CASE("CuckooHash hash1 and hash2 produce deterministic values", "[cuckoo][hash]") 
{
    CuckooHash<int, std::string> hash_table;
    int key = 42;
    auto h1a = hash_table.hash1(key);
    auto h1b = hash_table.hash1(key);
    auto h2a = hash_table.hash2(key);
    auto h2b = hash_table.hash2(key);

    REQUIRE(h1a == h1b);        //same input should give same output
    REQUIRE(h2a == h2b);        //same input should give same output

    //hash1 and hash2 should not be identical functions
    REQUIRE(h1a != h2a);
}

TEST_CASE("CuckooHash handles collisions and displacement", "[cuckoo][collision]") 
{
    CuckooHash<int, std::string> hash_table(8);

    //insert multiple keys that are likely to collide
    for (int i = 0; i < 20; ++i)
        hash_table.emplace(i, "val" + std::to_string(i));

    for (int i = 0; i < 20; ++i) {
        auto* bucket = hash_table.find(i);
        REQUIRE(bucket != nullptr);
        REQUIRE(bucket->second == "val" + std::to_string(i));
    }
}

TEST_CASE("CuckooHash handles repeated rehashing without data loss", "[cuckoo][rehash][stress]") 
{
    CuckooHash<int, std::string> hash_table(2);

    for (int round = 0; round < 3; ++round) {
        for (int i = 0; i < 200; ++i)
            hash_table.emplace(i + round * 200, "v" + std::to_string(i));

        for (int i = 0; i < (round + 1) * 200; ++i) {
            auto* bucket = hash_table.find(i);
            REQUIRE(bucket != nullptr);
            REQUIRE(bucket->second == "v" + std::to_string(i % 200));
        }
    }
}

TEST_CASE("CuckooHash find on empty table returns nullptr", "[cuckoo][find][edge]") 
{
    CuckooHash<int, std::string> hash_table;
    REQUIRE(hash_table.find(10) == nullptr);
}

TEST_CASE("CuckooHash insert and find single element", "[cuckoo][edge]") 
{
    CuckooHash<int, std::string> hash_table;
    hash_table.emplace(42, "answer");
    auto* b = hash_table.find(42);
    REQUIRE(b != nullptr);
    REQUIRE(b->second == "answer");
}


TEST_CASE("CuckooHash merges duplicate keys in same bucket", "[cuckoo][duplicates]") 
{
    CuckooHash<int, std::vector<size_t>> hash_table;

    hash_table.emplace(10, {0});
    hash_table.emplace(21, {1});

    hash_table.emplace(10, {2});

    auto* bucket = hash_table.find(10);
    REQUIRE(bucket != nullptr);

    REQUIRE(bucket->second.size() == 2);
    REQUIRE(bucket->second[0] == 0);
    REQUIRE(bucket->second[1] == 2);

    auto* bucket2 = hash_table.find(21);
    REQUIRE(bucket2 != nullptr);
    REQUIRE(bucket2->second[0] == 1);
}


//int 32 test
TEST_CASE("CuckooHash<int32_t, vector<size_t>> basic insert/find", "[cuckoo][int32]") {
    CuckooHash<int32_t, std::vector<size_t>> hash_table;

    hash_table.emplace(10, vec({1, 2, 3}));
    hash_table.emplace(20, vec({4, 5}));
    hash_table.emplace(30, vec({6}));

    auto* bucket = hash_table.find(20);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == vec({4, 5}));
}

//
//int 64 test
//
TEST_CASE("CuckooHash<int64_t, vector<size_t>> insert and find", "[cuckoo][int64]") {
    CuckooHash<int64_t, std::vector<size_t>> hash_table;

    hash_table.emplace(10000000000LL, vec({10}));
    auto* bucket = hash_table.find(10000000000LL);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == vec({10}));
}

//
//double test
//
TEST_CASE("CuckooHash<double, vector<size_t>> handles floating-point keys", "[cuckoo][fp64]") {
    CuckooHash<double, std::vector<size_t>> hash_table;

    hash_table.emplace(3.14, vec({1}));
    hash_table.emplace(2.71, vec({2}));
    hash_table.emplace(1.41, vec({3}));

    auto* bucket = hash_table.find(2.71);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == vec({2}));
}

//
//string test
//
TEST_CASE("CuckooHash<string, vector<size_t>> works for string keys", "[cuckoo][varchar]") 
{
    CuckooHash<std::string, std::vector<size_t>> hash_table;

    hash_table.emplace("apple", vec({1, 2}));
    hash_table.emplace("banana", vec({3}));
    hash_table.emplace("cherry", vec({4, 5}));

    auto* bucket = hash_table.find("banana");
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == vec({3}));
}