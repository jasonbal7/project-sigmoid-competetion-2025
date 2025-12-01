#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <stdexcept>
#include <plan.h>
#include <table.h>


//Minimal descriptor for locating a VARCHAR payload inside the columnar store.
//Each field keeps the value small enough to fit comfortably in 64 bits.
struct StringRef {
    uint64_t table_id  : 12; // up to 4096 base tables
    uint64_t column_id : 8;  // up to 256 columns per table
    uint64_t page_idx  : 28; // more than enough pages
    uint64_t offset    : 16; // offset inside a page payload
};
static_assert(sizeof(StringRef) == 8, "StringRef must stay within 64 bits");

enum class value_type : uint8_t {
    Null,
    Int32,
    VarcharRef,
};

struct value_t {
    value_type tag{value_type::Null};
    int32_t   i32_value{0};
    StringRef string_ref{};

    static constexpr value_t make_null() noexcept { return {}; }

    static constexpr value_t make_int32(int32_t v) noexcept {
        value_t out;
        out.tag = value_type::Int32;
        out.i32_value = v;
        return out;
    }

    static constexpr value_t make_varchar(StringRef ref) noexcept {
        value_t out;
        out.tag = value_type::VarcharRef;
        out.string_ref = ref;
        return out;
    }

    constexpr bool is_null() const noexcept { return tag == value_type::Null; }
    constexpr bool is_int32() const noexcept { return tag == value_type::Int32; }
    constexpr bool is_varchar() const noexcept { return tag == value_type::VarcharRef; }
};

constexpr StringRef make_string_ref(uint16_t table,
                                    uint8_t column,
                                    uint32_t page,
                                    uint16_t offset) noexcept
{
    return StringRef{
        .table_id  = table,
        .column_id = column,
        .page_idx  = page,
        .offset    = offset,
    };
}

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
                