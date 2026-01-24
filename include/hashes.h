#pragma once   
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <string>
#include <type_traits>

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

//CRC32 (IEEE 802.3, reflected)
inline constexpr uint32_t crc32_polynomial = 0xEDB88320u;

inline const std::array<uint32_t, 256>& crc32_table() 
{
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (crc32_polynomial ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();
    return table;
}

inline uint32_t crc32_bytes(const void* data, size_t len) 
{
    const auto& t = crc32_table();
    auto*       p = static_cast<const uint8_t*>(data);
    uint32_t    crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc = (crc >> 8) ^ t[(crc ^ p[i]) & 0xFFu];
    }
    return crc ^ 0xFFFFFFFFu;
}

template <typename Key>
inline size_t crc32_hash(const Key& key) 
{
    if constexpr (std::is_enum_v<Key>) {
        using Under = std::underlying_type_t<Key>;
        using U = std::make_unsigned_t<Under>;
        U u = static_cast<U>(static_cast<Under>(key));
        uint32_t c = crc32_bytes(&u, sizeof(u));
        return static_cast<size_t>(c);
    }
    else if constexpr (std::is_integral_v<Key>) {
        using U = std::make_unsigned_t<Key>;
        U u = static_cast<U>(key);
        uint32_t c = crc32_bytes(&u, sizeof(u));
        return static_cast<size_t>(c);
    }
    else if constexpr (std::is_same_v<Key, double>) {
        uint64_t bits;
        std::memcpy(&bits, &key, sizeof(bits));
        uint32_t c = crc32_bytes(&bits, sizeof(bits));
        return static_cast<size_t>(c);
    }
    else if constexpr (std::is_same_v<Key, std::string>) {
        uint32_t c = crc32_bytes(key.data(), key.size());
        return static_cast<size_t>(c);
    }
    else {
        return std::hash<Key>{}(key);
    }
}

template <typename Key>
inline uint64_t hash_with_crc32(const Key& key) 
{
    uint64_t h = static_cast<uint64_t>(crc32_hash(key));
    //CRC32 is 32-bit; expand/mix to a 64-bit value so (h >> shift) is meaningful.
    h *= 11400714819323198485ull;
    h ^= h >> 33;
    return h;
}


//Fibonacci (multiplicative) hashing
inline size_t fibonacci_hash_int(size_t x) 
{
    if constexpr (sizeof(size_t) == 8) {
        return x * 11400714819323198485ull;
    } 
    else {
        return x * 2654435761u;
    }
}

inline size_t fibonacci_hash_double(double d) 
{
    uint64_t bits;
    std::memcpy(&bits, &d, sizeof(bits));
    return fibonacci_hash_int(static_cast<size_t>(bits));
}

inline size_t fibonacci_hash_string(const std::string& s) {
    // FNV-1a to fold bytes into an integer, then multiplicative hashing.
    size_t h = 1469598103934665603ull;
    for (unsigned char c : s) {
        h ^= static_cast<size_t>(c);
        h *= 1099511628211ull;
    }
    return fibonacci_hash_int(h);
}

template <typename Key>
inline size_t fibonacci_hash(const Key& key) 
{
    if constexpr (std::is_integral_v<Key> || std::is_enum_v<Key>) {
        return fibonacci_hash_int(static_cast<size_t>(key));
    }
    else if constexpr (std::is_same_v<Key, double>) {
        return fibonacci_hash_double(key);
    } 
    else if constexpr (std::is_same_v<Key, std::string>) {
        return fibonacci_hash_string(key);
    } 
    else {
        return std::hash<Key>{}(key);
    }
}