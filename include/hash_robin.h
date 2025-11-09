#pragma once
#include <vector>  
#include <cstddef>
#include <algorithm>
#include <hashes.h>
#include <iostream>

template <typename Key, typename Value>

    class RobinHoodHash {
        private: 
            struct Bucket {
                Key key;
                Value second;
                size_t psl; 
                bool occupied;

                Bucket(): psl(0), occupied(false) {}
            };

            std::vector <Bucket> table;  
            size_t num_elements;
            size_t mask;
            static constexpr double MAX_LOAD_FACTOR = 0.7;
            
            public: 
                RobinHoodHash(size_t initial_capacity = 64): table(initial_capacity), num_elements(0), mask(initial_capacity - 1) {}
                Bucket* find(const Key& key);
                Bucket* end() { return nullptr; }
                void emplace(const Key &key, const Value &value);
                size_t hash_func(const Key &key) const;  
                void rehash();
    };

template <typename Key, typename Value>
size_t RobinHoodHash<Key, Value>::hash_func(const Key &key) const 
{
    return fast_hash(key);
}

template <typename Key, typename Value>
void RobinHoodHash<Key, Value>::emplace(const Key &key, const Value &value)
{
    if ((num_elements + 1.0) / table.size() > MAX_LOAD_FACTOR) {
        rehash();
    }
   // std::cout << "rob " << std::endl;

    size_t idx = hash_func(key) & mask;
    size_t current_psl = 0;

    Key k = key;
    Value v = value;

    while (true) {
        Bucket &bucket = table[idx];

        if (!bucket.occupied) {         //not occupied put it in the bucket with index idx
            bucket.key = k;
            bucket.second = std::move(v);
            bucket.psl = current_psl;
            bucket.occupied = true;
            ++num_elements;
            return;
        }
        else {                                      //insert (5, [3]) into occupied bucket
            if (bucket.key == key) {                //key already exists change value
                bucket.second = std::move(value);
                return;
            }

            if (bucket.psl < current_psl) {      //check psl and "robin hood" swap
                std::swap(bucket.key, k);
                std::swap(bucket.second, v);
                std::swap(bucket.psl, current_psl);
            }
        }

        idx = (idx + 1) & mask;        //move to next bucket
        ++current_psl;
    }
}

template <typename Key, typename Value>
typename RobinHoodHash<Key, Value>::Bucket* RobinHoodHash<Key, Value>::find(const Key &key)
{
    size_t idx = fast_hash(key) & mask;
    size_t current_psl = 0;
   
    while (true) {
        Bucket& bucket = table[idx];

        if (!bucket.occupied || current_psl > bucket.psl) {   //if bucket not occupied or current psl greater than bucket psl key not found
            return nullptr;
        }

        if (bucket.key == key) {
            return &bucket;
        }

        idx = (idx + 1) & mask;
        ++current_psl;
    }
}


template <typename Key, typename Value>
void RobinHoodHash<Key, Value>::rehash()
{
    std::vector <Bucket> old_table = std::move(table);
    table.assign(old_table.size() * 2, Bucket());
    num_elements = 0;
    mask = table.size() - 1;

    for (auto &bucket: old_table) {
        if (bucket.occupied) {
            emplace(bucket.key, bucket.second);
        }
    }
}
