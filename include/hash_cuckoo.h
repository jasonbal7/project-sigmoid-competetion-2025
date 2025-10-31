#pragma once
#include <vector>  
#include <cstddef>
#include <algorithm>
#include "hashes.h"

template <typename Key, typename Value>
class CuckooHash {

    private:
        struct Bucket {
            Key key;
            Value second;
            bool occupied;

            Bucket(): occupied(false) {}
        };

        std::vector <Bucket> T1;
        std::vector <Bucket> T2;
        size_t num_elements;
        static constexpr double MAX_LOAD_FACTOR = 0.5;
        static constexpr size_t CYCLE_LIMIT = 64;

        public:
            CuckooHash(size_t initial_capacity = 64): T1(initial_capacity), T2(initial_capacity), num_elements(0) {}
            size_t hash1(const Key &key) const;
            size_t hash2(const Key &key) const;
            void emplace(const Key &key, const Value &value);
            Bucket *find(const Key &key);
            Bucket* end() { return nullptr; }
            void rehash();
};


template <typename Key, typename Value>
size_t CuckooHash<Key, Value>::hash1(const Key &key) const
{
    return std::hash<Key>()(key);
}

template <typename Key, typename Value>
size_t CuckooHash<Key, Value>::hash2(const Key &key) const
{
    if constexpr (std::is_integral_v<Key>) {
        return fast_mix(static_cast<size_t>(key));
    }
    else if constexpr (std::is_same_v<Key, std::string>) {
        return fast_hash_string(key);
    }
    else {
        return std::hash<Key>()(key);
    }
}

template <typename Key, typename Value> 
void CuckooHash<Key, Value>::emplace(const Key &key, const Value &value)
{
    if ((num_elements + 1.0) / (T1.size() + T2.size()) > MAX_LOAD_FACTOR) {
        rehash();
    }

    Key k = key;
    Value s = value;

    for (int i = 0; i < CYCLE_LIMIT; ++i) {

        size_t mask1 = T1.size() - 1;
        size_t idx1 = hash1(k) & mask1;
        if (!T1[idx1].occupied) {
            T1[idx1].key = k;
            T1[idx1].second = s;
            T1[idx1].occupied = true;
            num_elements++;
            return;
        } 
        else if (T1[idx1].key == k) {
            if constexpr (std::is_same_v<Value, std::vector<size_t>>) {
                T1[idx1].second.insert(T1[idx1].second.end(), s.begin(), s.end());
            } else {
                T1[idx1].second = s;
            }
            return;
        } 
        else {
            std::swap(k, T1[idx1].key);
            std::swap(s, T1[idx1].second);
        }

        size_t mask2 = T2.size() - 1;
        size_t idx2 = hash2(k) & mask2;
        if (!T2[idx2].occupied) {
            T2[idx2].key = k;
            T2[idx2].second = s;
            T2[idx2].occupied = true;
            num_elements++;
            return;
        } 
        else if (T2[idx2].key == k) {
            T2[idx2].second.insert(T2[idx2].second.end(), s.begin(), s.end());
            return;
        } 
        else {
            std::swap(k, T2[idx2].key);
            std::swap(s, T2[idx2].second);
        }
    }
    rehash();
    emplace(k, s);
}


template <typename Key, typename Value>
typename CuckooHash<Key, Value>::Bucket* CuckooHash<Key, Value>::find(const Key &key)
{
    size_t mask1 = T1.size() - 1;
    size_t idx1 = hash1(key) & mask1;
    if (T1[idx1].occupied && T1[idx1].key == key) {
        return &T1[idx1];   
    }
    size_t mask2 = T2.size() - 1;
    size_t idx2 = hash2(key) & mask2;
    if (T2[idx2].occupied && T2[idx2].key == key) {
        return &T2[idx2];
    }
    return nullptr;
}

template <typename Key, typename Value>
void CuckooHash<Key, Value>::rehash()
{
    std::vector<Bucket> old_T1 = std::move(T1);
    std::vector<Bucket> old_T2 = std::move(T2);
    T1.assign(old_T1.size() * 2, Bucket());
    T2.assign(old_T2.size() * 2, Bucket());
    num_elements = 0;

    for (auto &bucket : old_T1) {
        if (bucket.occupied) {
            emplace(bucket.key, bucket.second);
        }
    }

    for (auto &bucket : old_T2) {
        if (bucket.occupied) {
            emplace(bucket.key, bucket.second);
        }
    }
}