#pragma once   
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <limits>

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


//third hash functions for testing
inline size_t fast_hash3_int32(int32_t arg) 
{
    uint32_t a = static_cast<uint32_t>(arg);
    a = (a + 0x7ed55d16) + (a << 12);
    a = (a ^ 0xc761c23c) ^ (a >> 19);
    a = (a + 0x165667b1) + (a << 5);
    a = (a + 0xd3a2646c) ^ (a << 9);
    a = (a + 0xfd7046c5) + (a << 3);
    a = (a ^ 0xb55a4f09) ^ (a >> 16);
    return static_cast<size_t>(a);
}

inline size_t fast_hash3_int64(int64_t arg) 
{
    uint64_t key = static_cast<uint64_t>(arg);
    key = (~key) + (key << 21);
    key = key ^ (key >> 24);
    key = (key + (key << 3)) + (key << 8);
    key = key ^ (key >> 14);
    key = (key + (key << 2)) + (key << 4);
    key = key ^ (key >> 28);
    key = key + (key << 31);
    return static_cast<size_t>(key);
}

inline size_t fast_hash3_double(double arg) 
{
    uint64_t bits;
    std::memcpy(&bits, &arg, sizeof(arg));
    return fast_hash3_int64(static_cast<int64_t>(bits));
}

inline size_t fast_hash3_pointer(const void* ptr) 
{
    uint64_t bits = reinterpret_cast<uint64_t>(ptr);
    return fast_hash3_int64(static_cast<int64_t>(bits));
}

inline size_t fast_hash3_string(const std::string& arg) 
{
    uint32_t hash = 5381;
    for (char c : arg) {
        hash = (hash << 5) + hash + static_cast<uint32_t>(c); 
    }
    return static_cast<size_t>(hash);
}


template <typename T>
inline size_t fast_hash3(const T& arg) {
    if constexpr (std::is_same_v<T, int32_t>) {
        return fast_hash3_int32(arg);
    } 
    else if constexpr (std::is_same_v<T, int64_t>) {
        return fast_hash3_int64(arg);
    } 
    else if constexpr (std::is_same_v<T, double>) {
        return fast_hash3_double(arg);
    } 
    else if constexpr (std::is_pointer_v<T>) {
        return fast_hash3_pointer(arg);
    } 
    else if constexpr (std::is_same_v<T, std::string>) {
        return fast_hash3_string(arg);
    } 
    else {
        return std::hash<T>{}(arg); 
    }
}