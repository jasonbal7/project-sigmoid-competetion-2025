#pragma once
#include <vector>  
#include <cstddef>
#include <algorithm>
#include "hashes.h"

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
            static constexpr double MAX_LOAD_FACTOR = 0.7;
            
            public: 
                RobinHoodHash(size_t initial_capacity = 64): table(initial_capacity), num_elements(0) {}

                Bucket* find(const Key& key);
                Bucket* end() { return nullptr; }
                void emplace(const Key &key, const Value &value);
                size_t hash_func(const Key &key) const;  
                void rehash();
    };

template <typename Key, typename Value>
size_t RobinHoodHash<Key, Value>::hash_func(const Key &key) const 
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
void RobinHoodHash<Key, Value>::emplace(const Key &key, const Value &value)
{
    if ((num_elements + 1.0) / table.size() > MAX_LOAD_FACTOR) {
        rehash();
    }

    size_t mask = table.size() - 1;
    size_t idx = hash_func(key) & mask;
    size_t psl = 0;

    Key k = key;
    Value v = value;
    size_t current_psl = psl;

    while (true) {
        if (!table[idx].occupied) {         //not occupied put it in the bucket with index idx
            table[idx].key = k;
            table[idx].second = v;
            table[idx].psl = current_psl;
            table[idx].occupied = true;
            num_elements++;
            return;
        }
        else {                                      //insert (5, [3]) into occupied bucket
            if (table[idx].key == key) {            //key already exists append the value (5, [1,2]) -> (5, [1,2,3])
                table[idx].second.insert(table[idx].second.end(), value.begin(), value.end());
                return;
            }

            if (table[idx].psl < current_psl) {      //check psl and "robin hood" swap
                std::swap(table[idx].key, k);
                std::swap(table[idx].second, v);
                std::swap(table[idx].psl, current_psl);
            }
        }

        idx = (idx + 1) & mask;        //move to next bucket
        current_psl++;
    }
}

template <typename Key, typename Value>
typename RobinHoodHash<Key, Value>::Bucket* RobinHoodHash<Key, Value>::find(const Key &key)
{
    size_t mask = table.size() - 1;
    size_t idx = hash_func(key) & mask;
    size_t current_psl = 0;
   
    while (true) {
        Bucket &bucket = table[idx];

        if (!bucket.occupied || current_psl > bucket.psl) {   //if bucket not occupied or current psl greater than bucket psl key not found
            return nullptr;
        }

        if (bucket.key == key) {
            return &bucket;
        }

        idx = (idx + 1) & mask;
        current_psl++;  
    }
}


template <typename Key, typename Value>
void RobinHoodHash<Key, Value>::rehash()
{
    std::vector <Bucket> old_table = std::move(table);
    table.assign(old_table.size() * 2, Bucket());
    num_elements = 0;

    for (auto &bucket: old_table) {
        if (bucket.occupied) {
            emplace(bucket.key, bucket.second);
        }
    }
}