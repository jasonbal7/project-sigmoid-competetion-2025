#pragma once   
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <limits>

inline size_t next_power_of_two(size_t n) 
{
    if (n == 0) return 1;
    n--;
    n |= n >> 1;
    n |= n >> 2;
    n |= n >> 4;
    n |= n >> 8;
    n |= n >> 16;
    n |= n >> 32;
    return n + 1;
}

inline size_t fast_hash_int(size_t x) 
{
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return x;
}

inline size_t fast_hash_double(double d) 
{
    static_assert(sizeof(double) == sizeof(uint64_t), "unexpected double size");
    uint64_t bits;
    std::memcpy(&bits, &d, sizeof(double));
    if (bits == 0x8000000000000000ULL) bits = 0;
    return fast_hash_int(bits);
}

inline size_t fast_hash_string(const std::string& s) 
{
    size_t hash = 1469598103934665603ULL;
    for (unsigned char c : s) {
        hash ^= c;
        hash *= 1099511628211ULL;
    }
    return hash;
}

template <typename Key>
inline size_t fast_hash(const Key& key) 
{
    if constexpr (std::is_integral_v<Key>) {
        return fast_hash_int(static_cast<size_t>(key));
    }
    else if constexpr (std::is_same_v<Key, double>) {
        return fast_hash_double(key);
    }
    else if constexpr (std::is_same_v<Key, std::string>) {
        return fast_hash_string(key);
    }
    else {
        return std::hash<Key>{}(key);
    }
}


//second hash functions for cuckoo hashing
inline size_t fast_hash2_int(size_t x) 
{
    return x * 0x9e3779b97f4a7c15ULL;
}


inline size_t fast_hash2_double(double d) 
{
    uint64_t bits;
    std::memcpy(&bits, &d, sizeof(bits));
    return fast_hash2_int(bits);
}


inline size_t fast_hash2_string(const std::string& s) 
{
    size_t hash = 2166136261ULL;
    for (unsigned char c : s) {
        hash = (hash ^ c) * 16777619ULL;
    }
    return hash;
}

template <typename Key>
inline size_t fast_hash2(const Key& key) 
{
    if constexpr (std::is_integral_v<Key>) {
        return fast_hash2_int(static_cast<size_t>(key));
    }
    else if constexpr (std::is_same_v<Key, double>) {
        return fast_hash2_double(key);
    } 
    else if constexpr (std::is_same_v<Key, std::string>) {
        return fast_hash2_string(key);
    } 
    else {
        return std::hash<Key>{}(key);
    }
}


inline size_t fast_hash3_int(size_t x)
{
    x = (x ^ 0x2bd7a6a6efc8a3b1ULL) * 0x4f1bbcdcbfa54011ULL;
    x ^= (x >> 27);
    x *= 0x3c79ac492ba7b653ULL;
    x ^= (x >> 33);
    return x;
}


inline size_t fast_hash3_double(double d)
{
    uint64_t bits;
    std::memcpy(&bits, &d, sizeof(bits));
    if (bits == 0x8000000000000000ULL) bits = 0; // normalize -0.0
    return fast_hash2_int(bits);
}

inline size_t fast_hash3_string(const std::string& s)
{
    size_t hash = 0x4f1bbcdcbfa54011ULL; // seed

    for (unsigned char c : s) {
        hash ^= (size_t)c * 0x3c79ac492ba7b653ULL;
        hash = (hash << 23) | (hash >> 41);
        hash *= 0x1c69b3f74ac4ae35ULL;
    }
    return fast_hash2_int(hash);
}

template <typename Key>
inline size_t fast_hash3(const Key& key)
{
    if constexpr (std::is_integral_v<Key>) {
        return fast_hash3_int(static_cast<size_t>(key));
    }
    else if constexpr (std::is_same_v<Key, double>) {
        return fast_hash3_double(key);
    }
    else if constexpr (std::is_same_v<Key, std::string>) {
        return fast_hash3_string(key);
    }
    else {
        return std::hash<Key>{}(key);
    }
}

