#pragma once
#include <vector>  
#include <cstddef>
#include <algorithm>
#include <cstdint>
#include <hashes.h>
#include <iostream>
// false 2a 2b  2d 3c 
using Bitmap = uint32_t;

// check if bit at pos is 1
inline bool bitmap_check(Bitmap b, int pos) {
    return (b >> pos) & 1ULL;
}
//set bit to 1
inline void bitmap_set(Bitmap& b, int pos) {
    b |= (1ULL << pos);
}
//set bit to 0
inline void bitmap_clear(Bitmap& b, int pos) {
    b &= ~(1ULL << pos);
}
//toggle bit
inline void bitmap_toggle(Bitmap& b, int pos) {
    b ^= (1ULL << pos);
}




template <typename Key, typename Value>

    class HopscotchHash {
        private: 
            struct Bucket {

                Key key;
                Value second;
                Bitmap bitmap_info; 
                int32_t hop_distance;
                bool occupied;
                
                Bucket(): bitmap_info(0), occupied(false), hop_distance(0)  {}
            };

            std::vector <Bucket> table;  
            size_t num_elements;
            size_t mask;
            static constexpr size_t HOP_DISTANCE = 32;
            static constexpr double MAX_LOAD_FACTOR = 0.6;
            
            public: 
                HopscotchHash(size_t initial_capacity = 64): table(initial_capacity), num_elements(0), mask(initial_capacity - 1) {}
                Bucket* find(const Key& key);
                Bucket* end() { return nullptr; }

                size_t find_indx(const Key& key);
                void emplace(const Key &key, const Value &value);
                void rehash();

                size_t hash_func(const Key &key) const; 
    };

template <typename Key, typename Value>
size_t HopscotchHash<Key, Value>::hash_func(const Key &key) const 
{
    return fast_hash(key);
}

template <typename Key, typename Value>
void HopscotchHash<Key, Value>::emplace(const Key &key, const Value &value)
{

    if ((num_elements + 1.0) / table.size() > MAX_LOAD_FACTOR) {
        rehash();
    }


    size_t home = hash_func(key) & mask;
    size_t idx = home;
    Bucket new_bucket;

    new_bucket.key = key;
    new_bucket.second = value;
    new_bucket.occupied = true;
    //std::cout << "hopi " << std::endl;
    Bucket* exist_bucket = find(key);
    if (exist_bucket != nullptr) {
        //key already exists, append value
        exist_bucket->second = value;
        return;
    }

    if (table[idx].bitmap_info == 0xFFFFFFFFu) {//all bits are 1, no space in hop distance

        rehash();
        emplace(key, value);
        return;
    }

    while(table[idx].occupied) {   //move to next empty bucket
        idx = (idx + 1) & mask;       
        new_bucket.hop_distance++;
    }

    while(new_bucket.hop_distance >= HOP_DISTANCE){
        bool moved =  false;

        for (int i = HOP_DISTANCE - 1;  i > 0 ; i--){ 

            int neighbor_idx = (idx - i) & mask;
            Bucket &neighbor_bucket = table[neighbor_idx];

            if (neighbor_bucket.hop_distance  + i < HOP_DISTANCE) { 
                // Move the neighbor to the empty spot
                table[idx].occupied = true;
                table[idx].key = neighbor_bucket.key;
                table[idx].second = neighbor_bucket.second;
                table[idx].hop_distance = neighbor_bucket.hop_distance + i;

                size_t neighbor_home = (neighbor_idx - neighbor_bucket.hop_distance) & mask;
                // Update the bitmap of the neighbor's original bucket
                bitmap_set(table[neighbor_home].bitmap_info, neighbor_bucket.hop_distance + i);
                bitmap_clear(table[neighbor_home].bitmap_info, neighbor_bucket.hop_distance);

                neighbor_bucket.occupied = false;
                neighbor_bucket.hop_distance = 0;   
                new_bucket.hop_distance -= i;

                idx = (idx - i) & mask;
                moved = true;
                break;
            }

        }

        if (!moved) {
            rehash();
            emplace(key, value);
            return;
        }

    }
    // Place the new bucket in the found position
    table[idx].key = new_bucket.key;
    table[idx].second = new_bucket.second;
    table[idx].hop_distance = new_bucket.hop_distance;
    table[idx].occupied = true;


    bitmap_set(table[home].bitmap_info, new_bucket.hop_distance); //update bitmap of the original bucket

    num_elements++;
    return;
}


template <typename Key, typename Value>
typename HopscotchHash<Key, Value>::Bucket* HopscotchHash<Key, Value>::find(const Key &key)
{

    size_t idx = hash_func(key) & mask;
    int i = 0;

    if (table[idx].key == key && table[idx].occupied) {
        return &table[idx];
    }

    uint32_t bm = table[idx].bitmap_info;
    while (bm) {
        unsigned off = __builtin_ctz(bm); // index of lowest 1 bit [0..31]
        size_t pos = (idx + off) & mask;
        Bucket &b = table[pos];
        if (b.occupied && b.key == key) return &b;
        bm &= (bm - 1); // clear that lowest 1 bit
    }
    return nullptr;
}


template <typename Key, typename Value>
void HopscotchHash<Key, Value>::rehash()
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


template <typename Key, typename Value>
size_t HopscotchHash<Key, Value>::find_indx(const Key &key)
{

    size_t idx = hash_func(key) & mask;
    int i = 0;

    if (table[idx].key == key && table[idx].occupied) {
        return idx;
    }

    uint32_t bm = table[idx].bitmap_info;
    while (bm) {
        unsigned off = __builtin_ctz(bm); // index of lowest 1 bit [0..31]
        size_t pos = (idx + off) & mask;
        Bucket &b = table[pos];
        if (b.occupied && b.key == key) return pos;
        bm &= (bm - 1); // clear that lowest 1 bit
    }
    return (size_t)-1;
}

