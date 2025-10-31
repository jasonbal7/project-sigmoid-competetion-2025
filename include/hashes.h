#pragma once   
#include <cstddef>
#include <string>

inline size_t fast_mix(size_t x)                    //hash function for ints
{
    x ^= x >> 23;
    x *= 0x2127599bf4325c37ULL;
    x ^= x >> 47;
    return x;
}

inline size_t fast_hash_string(const std::string &s)            //hash function for strings
{
    size_t hash = 5381;
    for (unsigned char c : s)
        hash = ((hash << 5) + hash) + c; //hash * 33 + c
    return hash;
}