#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <stdexcept>
#include <plan.h>
#include <table.h>

// ------------------------------------------------------------
// 60-bit packed VARCHAR reference
// ------------------------------------------------------------
//
// Layout (60 bits total):
//
//  bits 59..48 : table_id   (12 bits)
//  bits 47..40 : column_id  ( 8 bits)
//  bits 39..12 : page_idx   (28 bits)
//  bits 11..0  : offset     (12 bits)
//
// All packed into a uint64_t (top 4 bits unused).
// Compatible with SIGMOD requirements (< 64 bits).
//
// ------------------------------------------------------------

static inline 
uint64_t pack_string_ref(uint16_t table_id, uint8_t columnd_id, uint32_t page_idx, uint16_t offset) 
{
    uint64_t t = (uint64_t)table_id & 0xFFFu;        //12 bits
    uint64_t c = (uint64_t)columnd_id & 0xFFu;       // 8 bits
    uint64_t p = (uint64_t)page_idx & 0x0FFFFFFu;    //28 bits
    uint64_t o = (uint64_t)offset & 0x0FFFu;         //12 bits

    return (t << 48) | (c << 40) | (p << 12) | o;
}

// ------------------------------------------------------------
// Value Type (2 bits used inside value_t)
// ------------------------------------------------------------
//
// 00 = Null
// 01 = Int32
// 10 = VarcharRef
//
// ------------------------------------------------------------


enum class value_type : uint8_t {
    Null = 0,
    Int32 = 1,
    VarcharRef = 2,
};


// ------------------------------------------------------------
// COMPACT 64-BIT VALUE
// ------------------------------------------------------------
//
// The entire value, including tag and payload,
// fits inside ONE uint64_t (8 bytes total).
//
// Layout:
//
//   [ 62 .............. 2 ]  [ 1 .. 0 ]
//     payload (62 bits)       type tag
//
// ------------------------------------------------------------

struct value_t {
    uint64_t raw{0};

    value_type tag() {
        return (value_type)(raw & 0x3ull);
    }

    bool is_null() { return tag() == value_type::Null; }
    bool is_int32() { return tag() == value_type::Int32; }
    bool is_varchar() { return tag() == value_type::VarcharRef; }

    static value_t make_null() {
        return value_t{0ull};
    }

    static value_t make_int32(int32_t v) {
        uint64_t payload = (uint64_t)(uint32_t)v;  //lower 32 bits
        uint64_t tag = (uint64_t)value_type::Int32;
        return value_t{ (payload << 2) | tag };
    }

    static value_t make_varchar(uint64_t packed_ref) {
        uint64_t tag = (uint64_t)value_type::VarcharRef;
        return value_t{ (packed_ref << 2) | tag };
    }

    int32_t get_int32() {
        return (int32_t)(raw >> 2);
    }

    uint64_t get_string_ref() {
        return raw >> 2;   
    }
};

static_assert(sizeof(value_t) == 8, "value_t must be exactly 64 bits");

struct ColumnarTable;
    
std::vector<std::vector<value_t>> copy_scan_vt(
    const ColumnarTable& table, 
    const std::vector<std::tuple<size_t, DataType>>& output_attrs,
    size_t table_id) 
{
    namespace views = ranges::views;
    std::vector<std::vector<value_t>> results(
        table.num_rows, 
        std::vector<value_t>(output_attrs.size(), value_t::make_null()));

    for (size_t column_idx = 0; column_idx < output_attrs.size(); ++column_idx) {
        size_t in_col_idx = std::get<0>(output_attrs[column_idx]);
        auto& column = table.columns[in_col_idx];

        size_t row_idx = 0;
        for (size_t page_idx = 0; page_idx < column.pages.size(); ++page_idx) {
            auto* page = column.pages[page_idx]->data;
            auto num_rows = *reinterpret_cast<uint16_t*>(page);
            auto num_non_nulls = *reinterpret_cast<uint16_t*>(page + 2);
            auto* bitmap = reinterpret_cast<uint8_t*>(page + PAGE_SIZE - (num_rows + 7) / 8);
            switch (column.type) {
                case DataType::INT32: {
                    auto* data_begin = reinterpret_cast<int32_t*>(page + 4);
                    size_t data_idx = 0;
                    for (uint16_t i = 0; i < num_rows; ++i) {
                        if (bitmap[i / 8] & (1u << (i % 8))) {
                            auto value = data_begin[data_idx++];
                            if (row_idx >= table.num_rows) {
                                throw std::runtime_error("row_idx");
                            }
                            results[row_idx++][column_idx] = value_t::make_int32(value);
                        }
                        else {
                            ++row_idx;
                        }
                    }
                    break;
                }
                case DataType::VARCHAR: {
                    if (num_rows == 0xffff || num_rows == 0xfffe) {
                        // Long string page
                        if (num_rows == 0xffff) {
                            // first page of long string
                            results[row_idx++][column_idx] = value_t::make_varchar(
                                make_string_ref(table_id, in_col_idx, page_idx, 0));
                        }
                        // 0xfffe continuation pages are ignored here; we only store reference
                    } else {
                        // Normal page
                        auto* offsets = reinterpret_cast<uint16_t*>(page + 4);
                        auto* char_data = reinterpret_cast<char*>(page + 4 + num_non_null * 2);
                        size_t data_idx = 0;
                        for (uint16_t i = 0; i < num_rows; ++i) {
                            if (bitmap[i / 8] & (1 << (i % 8))) {
                                results[row_idx++][column_idx] = value_t::make_varchar(
                                    make_string_ref(table_id, in_col_idx, page_idx, data_idx++));
                            } else {
                                ++row_idx; // NULL already initialized
                            }
                        }
                    }
                    break;
                }
                default:
                    throw std::runtime_error("Unsupported data type in scan_to_value_t");
            }
        }
    }

    return results;
}
                