#include <catch2/catch_test_macros.hpp>
#include <table.h>
#include <plan.h>
#include <hash_hopscotch.h>


//helper function to create vectors fast
static std::vector<size_t> vec(std::initializer_list<size_t> v) 
{
    return std::vector<size_t>(v);
}

//basicn insert and find 
TEST_CASE("HopscotchHash basic insert and find", "[hopscotch]") 
{
    HopscotchHash<int, std::string> hash_table;
    hash_table.emplace(1, "one");
    hash_table.emplace(2, "two");
    hash_table.emplace(3, "three");

    auto* bucket = hash_table.find(2);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == "two");
}

//rehash and growth
TEST_CASE("HopscotchHash handles rehashing correctly", "[hopscotch][rehash]") 
{
    HopscotchHash<int, std::string> hash_table(4);
    for (int i = 0; i < 50; ++i)
        hash_table.emplace(i, "v" + std::to_string(i));

    for (int i = 0; i < 50; ++i) {
        auto* bucket = hash_table.find(i);
        REQUIRE(bucket != nullptr);
        REQUIRE(bucket->second == "v" + std::to_string(i));
    }
}

//hash function test
TEST_CASE("HopscotchHash hash_func produces deterministic values", "[hopscotch][hash]") 
{
    HopscotchHash<int, std::string> hash_table;
    int key = 42;
    auto h1 = hash_table.hash_func(key);
    auto h2 = hash_table.hash_func(key);
    REQUIRE(h1 == h2);
}

//collision handling
TEST_CASE("HopscotchHash handles collisions", "[hopscotch][collision]") 
{
    HopscotchHash<int, std::string> hash_table(8);
    for (int i = 0; i < 20; ++i)
        hash_table.emplace(i, "val" + std::to_string(i));

    for (int i = 0; i < 20; ++i) {
        auto* bucket = hash_table.find(i);
        REQUIRE(bucket != nullptr);
        REQUIRE(bucket->second == "val" + std::to_string(i));
    }
}

//empty table edge case
TEST_CASE("HopscotchHash find on empty table returns nullptr", "[hopscotch][edge]") 
{
    HopscotchHash<int, std::string> hash_table;
    REQUIRE(hash_table.find(10) == nullptr);
}




TEST_CASE("HopscotchHash find and insert for vector", "[hopscotch][vector]") 
{
    HopscotchHash<int, std::vector<size_t>> hash_table;

    hash_table.emplace(5, {0});
    hash_table.emplace(12, {1});
    hash_table.emplace(6, {2});
    hash_table.emplace(1, {3});

    auto* bucket = hash_table.find(5);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second.size() == 1);
    REQUIRE(bucket->second[0] == 0);

    auto* bucket2 = hash_table.find(12);
    REQUIRE(bucket2 != nullptr);
    REQUIRE(bucket2->second[0] == 1);
}

//int 32
TEST_CASE("HopscotchHash<int32_t, vector<size_t>> basic insert/find", "[hopscotch][int32]") 
{
    HopscotchHash<int32_t, std::vector<size_t>> hash_table;
    hash_table.emplace(10, vec({1, 2, 3}));
    hash_table.emplace(20, vec({4, 5}));
    hash_table.emplace(30, vec({6}));

    auto* bucket = hash_table.find(20);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == vec({4, 5}));
}

//int 64
TEST_CASE("HopscotchHash<int64_t, vector<size_t>> insert/find", "[hopscotch][int64]") 
{
    HopscotchHash<int64_t, std::vector<size_t>> hash_table;
    hash_table.emplace(10000000000LL, vec({10}));

    auto* bucket = hash_table.find(10000000000LL);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == vec({10}));
}

//double type
TEST_CASE("HopscotchHash<double, vector<size_t>> handles floating-point keys", "[hopscotch][fp64]") 
{
    HopscotchHash<double, std::vector<size_t>> hash_table;
    hash_table.emplace(3.14, vec({1}));
    hash_table.emplace(2.71, vec({2}));
    hash_table.emplace(1.41, vec({3}));

    auto* bucket = hash_table.find(2.71);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == vec({2}));
}

//string type 
TEST_CASE("HopscotchHash<string, vector<size_t>> works for string keys", "[hopscotch][varchar]") 
{
    HopscotchHash<std::string, std::vector<size_t>> hash_table;
    hash_table.emplace("apple", vec({1, 2}));
    hash_table.emplace("banana", vec({3}));
    hash_table.emplace("cherry", vec({4, 5}));

    auto* bucket = hash_table.find("banana");
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == vec({3}));
}

//insertion order test should not matter
TEST_CASE("HopscotchHash: insertion order does not affect lookup", "[hopscotch][order]") 
{
    HopscotchHash<int, int> h1;
    HopscotchHash<int, int> h2;

    std::vector<int> keys = {10, 5, 22, 7, 15};
    for (int k : keys) h1.emplace(k, k * 10);

    std::reverse(keys.begin(), keys.end());
    for (int k : keys) h2.emplace(k, k * 10);

    for (int k : {10,5,22,7,15})
    {
        REQUIRE(h1.find(k) != nullptr);
        REQUIRE(h2.find(k) != nullptr);
        REQUIRE(h1.find(k)->second == h2.find(k)->second);
    }
}


//duplicate key insertion
TEST_CASE("HopscotchHash handles duplicate key insertion by updating value", "[hopscotch][duplicate]") 
{
    HopscotchHash<int, std::string> hash_table;
    hash_table.emplace(1, "one");
    hash_table.emplace(1, "uno"); // Insert duplicate key with different value
    auto* bucket = hash_table.find(1);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == "uno");
}


