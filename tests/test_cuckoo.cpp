#include <catch2/catch_test_macros.hpp>
#include <table.h>
#include <plan.h>
#include <hash_cuckoo.h>

TEST_CASE("CuckooHash basic insert and find", "[cuckoo]") 
{
    CuckooHash<int, std::string> map;

    map.emplace(1, "one");
    map.emplace(2, "two");
    map.emplace(3, "three");

    auto* bucket = map.find(2);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == "two");
}

TEST_CASE("CuckooHash overwrite existing key", "[cuckoo]") 
{
    CuckooHash<int, std::string> map;
    map.emplace(1, "first");
    map.emplace(1, "second");

    auto* bucket = map.find(1);
    REQUIRE(bucket != nullptr);
    REQUIRE(bucket->second == "second");
}

TEST_CASE("CuckooHash rehashes correctly", "[cuckoo]") 
{
    CuckooHash<int, std::string> map(4); 
    for (int i = 0; i < 50; ++i)
        map.emplace(i, "v" + std::to_string(i));

    for (int i = 0; i < 50; ++i) {
        auto* bucket = map.find(i);
        REQUIRE(bucket != nullptr);
        REQUIRE(bucket->second == "v" + std::to_string(i));
    }
}