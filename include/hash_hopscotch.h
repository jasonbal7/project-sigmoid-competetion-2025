#pragma once
#include <vector>  
#include <cstddef>
#include <algorithm>
#include <cstdint>


using Bitmap = uint32_t;

// check if bit at pos is 1
inline bool bitmap_check(Bitmap b, size_t pos) {
    return (b >> pos) & 1ULL;
}
//set bit to 1
inline void bitmap_set(Bitmap& b, size_t pos) {
    b |= (1ULL << pos);
}
//set bit to 0
inline void bitmap_clear(Bitmap& b, size_t pos) {
    b &= ~(1ULL << pos);
}
//toggle bit
inline void bitmap_toggle(Bitmap& b, size_t pos) {
    b ^= (1ULL << pos);
}

//return positions of bits set to 1
std::vector<size_t> bitmap_one_positions(Bitmap b) {
    std::vector<size_t> pos;

    for (size_t i = 0; i < 32; i++)
        if ((b >> i) & 1ULL)
            pos.push_back(i);

    return pos;
}
//return positions of bits set to 0
std::vector<size_t> bitmap_zero_positions(Bitmap b) {
    std::vector<size_t> pos;

    for (size_t i = 0; i < 32; i++)
        if (!((b >> i) & 1ULL))
            pos.push_back(i);
    return pos;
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

            static constexpr size_t HOP_DISTANCE = 32;
            static constexpr double MAX_LOAD_FACTOR = 0.7;
            
            public: 
                HopscotchHash(size_t initial_capacity = 64): table(initial_capacity), num_elements(0) {}

                Bucket* find(const Key& key);
                Bucket* end() { return nullptr; }

                void emplace(const Key &key, const Value &value);
                void rehash();

                size_t hash_func(const Key &key) const; 
    };

template <typename Key, typename Value>
size_t HopscotchHash<Key, Value>::hash_func(const Key &key) const 
{
    return std::hash<Key>()(key) % table.size();
}

template <typename Key, typename Value>
void HopscotchHash<Key, Value>::emplace(const Key &key, const Value &value)
{
    if ((num_elements + 1.0) / table.size() > MAX_LOAD_FACTOR) {
        rehash();
    }

    size_t mask = table.size() - 1;
    size_t idx = hash_func(key) & mask;
    Bucket new_bucket;

    new_bucket.key = key;
    new_bucket.second = value;
    new_bucket.occupied = true;

    if(table[idx].bitmap_info ^ 0xFFFFFFFF == 0) {
        rehash();
    }

   // std :: vector<size_t> zero_positions = bitmap_zero_positions(table[idx].bitmap_info);

    
    if (!table[idx].occupied) {         //not occupied put it in the bucket with index idx
        table[idx] = new_bucket;
        bitmap_set(table[(idx - new_bucket.hop_distance)& mask].bitmap_info, new_bucket.hop_distance); //update bitmap of the original bucket 

        num_elements++;
        return;
    }
    else {                              
        if (table[idx].key == key) {            //key already exists append the value
            table[idx].second.insert(table[idx].second.end(), value.begin(), value.end());
            return;
        }

        while(!table[idx].occupied) {
            idx = (idx + 1) & mask;        //move to next empty bucket
            new_bucket.hop_distance++;
        }

        while(new_bucket.hop_distance >= HOP_DISTANCE){
            bool moved =  false;

            for (size_t i = 1; i < HOP_DISTANCE; i++){

                size_t neighbor_idx = (idx - i) & mask;
                Bucket &neighbor_bucket = table[neighbor_idx];

                if (neighbor_bucket.hop_distance  + i < 32)  {
                    // Move the neighbor to the empty spot
                    table[idx] = neighbor_bucket;
                    // Update the bitmap of the neighbor's original bucket
                    bitmap_set(table[(neighbor_idx - neighbor_bucket.hop_distance ) & mask].bitmap_info, new_bucket.hop_distance - i);
                    bitmap_clear(table[(neighbor_idx - neighbor_bucket.hop_distance) & mask].bitmap_info, neighbor_bucket.hop_distance);
  
                    table[idx].hop_distance += i;
                    idx -= i;
                    new_bucket.hop_distance -= i;

                    moved = true;
                    break;
                }

            }
            if (!moved) {
                rehash();
                break;
            }

        }
        table[idx] = new_bucket;
        bitmap_set(table[(idx - new_bucket.hop_distance) & mask].bitmap_info, new_bucket.hop_distance); //update bitmap of the original bucket

        num_elements++;
        return;
        }
        
}


template <typename Key, typename Value>
typename HopscotchHash<Key, Value>::Bucket* HopscotchHash<Key, Value>::find(const Key &key)
{
    size_t mask = table.size() - 1;
    size_t idx = hash_func(key) & mask;
    size_t i = 0;
    std ::vector<size_t> one_positions = bitmap_one_positions(table[idx].bitmap_info);


    if(!table[idx].occupied){
        return nullptr;
    }

    while (i < one_positions.size()) {
        size_t pos = one_positions[i];
        Bucket &bucket = table[pos];

        if (bucket.key == key) {
            return &bucket;
        }
        i++;
    }
    return nullptr;
}


template <typename Key, typename Value>
void HopscotchHash<Key, Value>::rehash()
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

