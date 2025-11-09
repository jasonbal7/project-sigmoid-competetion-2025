#pragma once
#include <vector>  
#include <cstddef>
#include <algorithm>
#include <hashes.h>
#include <iostream>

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
        size_t mask1;
        size_t mask2;
        static constexpr double MAX_LOAD_FACTOR = 0.5;
        //static constexpr size_t CYCLE_LIMIT = 64;

        public:
            CuckooHash(size_t initial_capacity = 64): T1(initial_capacity), T2(initial_capacity), 
            num_elements(0), mask1(initial_capacity - 1), mask2(initial_capacity - 1) {}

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
    return fast_hash(key);
}

template <typename Key, typename Value>
size_t CuckooHash<Key, Value>::hash2(const Key &key) const
{
    return fast_hash2(key);
}

template <typename Key, typename Value> 
void CuckooHash<Key, Value>::emplace(const Key &key, const Value &value)
{
    if ((num_elements + 1.0) / (T1.size() + T2.size()) > MAX_LOAD_FACTOR) {
        rehash();
    }

    //std::cout << "cuckoo " << std::endl;

    Key k = key;
    Value v = value;

    size_t moves = 0;
    size_t h1 = hash1(k);
    size_t h2 = hash2(k);

    while (true) {

        //search for table 
        size_t idx1 = h1 & mask1;
        Bucket &b1 = T1[idx1];

        if (!b1.occupied) {
            b1.key = std::move(k);
            b1.second = std::move(v);
            b1.occupied = true;
            ++num_elements;
            return;
        }

        if (b1.key == k) {             
            b1.second = std::move(v);
            return;
        }

        std::swap(k, b1.key);
        std::swap(v, b1.second);
        ++moves;

        if (moves >= num_elements) {
            rehash();
            moves = 0;
            h1 = hash1(k);
            h2 = hash2(k);
            continue;
        }

        //for the new key k (swap has happened), compute hash function 2 and try t2
        h2 = hash2(k);

        //search for table 2 
        size_t idx2 = h2 & mask2;
        Bucket &b2 = T2[idx2];

        if (!b2.occupied) {
            b2.key = std::move(k);
            b2.second = std::move(v);
            b2.occupied = true;
            ++num_elements;
            return;
        }
        if (b2.key == k) {
            b2.second = std::move(v);
            return;
        }

        std::swap(k, b2.key);
        std::swap(v, b2.second);
        ++moves;

        if (moves >= num_elements) {
            rehash();
            moves = 0;
            h1 = hash1(k);
            h2 = hash2(k);
            continue;
        }
        //for the new key k (swap has happened), compute hash function 1 and try t1 again
        h1 = hash1(k);
    }
}

template <typename Key, typename Value>
typename CuckooHash<Key, Value>::Bucket* CuckooHash<Key, Value>::find(const Key &key)
{
    size_t idx1 = hash1(key) & mask1;
    if (T1[idx1].occupied && T1[idx1].key == key) {
        return &T1[idx1];   
    }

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
    mask1 = T1.size() - 1; 
    mask2 = T2.size() - 1;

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