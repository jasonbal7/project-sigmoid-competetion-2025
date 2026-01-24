#include <catch2/catch_test_macros.hpp>
#include <vector>
#include <string>
#include <algorithm>
#include <cstdint>
#include <hash_unchained.h>

namespace {
std::vector<size_t> vec(std::initializer_list<size_t> v)
{
    return std::vector<size_t>(v);
}
} // namespace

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

TEST_CASE("UnchainedHash::for_each_match enumerates duplicates", "[unchained][for_each_match]")
{
    UnchainedHash<int32_t, size_t> h(64);

    h.emplace(10, 1);
    h.emplace(10, 2);
    h.emplace(10, 3);
    h.emplace(20, 4);
    h.finalize();

    size_t count = 0;
    size_t sum = 0;
    h.for_each_match(10, [&](const auto& b) {
        ++count;
        sum += b.second;
    });

    REQUIRE(count == 3);
    REQUIRE(sum == 1 + 2 + 3);

    auto* b20 = h.find(20);
    REQUIRE(b20 != nullptr);
    REQUIRE(b20->second == 4);
}