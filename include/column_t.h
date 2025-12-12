#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include <stdexcept>
#include <tuple>

#include "plan.h"
#include "value_t.h"

//physical storage page for a column
struct ColumnPage {
    
    static constexpr size_t page_size = 1024;           
    value_t data[page_size];                                    //value_t is 64 bits * 1024 = 8KB
    uint8_t null_bitmap[(page_size + 7) / 8]{};                 //bitmap for null values
    uint16_t count{0};

    void set_null(size_t idx) 
    {
        size_t byte_idx = idx / 8;
        size_t bit_idx  = idx % 8;
        null_bitmap[byte_idx] |= (1u << bit_idx);
    }

    void clear_null(size_t idx) 
    {
        size_t byte_idx = idx / 8;
        size_t bit_idx  = idx % 8;
        null_bitmap[byte_idx] &= ~(1u << bit_idx);
    }

    bool is_null(size_t idx) const 
    {
        size_t byte_idx = idx / 8;
        size_t bit_idx  = idx % 8;
        return null_bitmap[byte_idx] & (1u << bit_idx);
    }

    bool full() const { return count >=  page_size; }
};


//this represents a column in a columnar table
struct column_t {

    DataType type;
    std::vector<ColumnPage> pages;
    size_t total_rows{0};

    explicit column_t(DataType type): type(type) {}

    ColumnPage* ensure_back_page() 
    {
        if (pages.empty() || pages.back().full()) {
            pages.emplace_back();
        }
        return &pages.back();
    }

    void append(value_t val) 
    {
        ColumnPage* page = ensure_back_page();
        size_t idx = page->count;
        if (val.is_null()) {
            page->set_null(idx);
            page->data[idx] = value_t::make_null();
        }
        else {
            page->clear_null(idx);
            page->data[idx] = val;
        }
        ++page->count;
        ++total_rows;
    }

    void append_int32(int32_t v) { append(value_t::make_int32(v)); }

    void append_varchar(uint64_t packed_ref) { append(value_t::make_varchar(packed_ref)); }

    void append_null() { append(value_t::make_null()); }

    value_t value_at(size_t row_idx) const 
    {
        if (row_idx >= total_rows) {
            throw std::out_of_range("column_t::value_at row_idx out of range");
        }
        size_t page_idx = row_idx / ColumnPage::page_size;
        size_t offset = row_idx % ColumnPage::page_size;
        const ColumnPage& page = pages[page_idx];
        return page.data[offset];
    }

    bool is_null_row(size_t row_idx) const 
    {
        if (row_idx >= total_rows) {
            throw std::out_of_range("column_t::is_null_row row_idx out of range");
        }
        size_t page_idx = row_idx / ColumnPage::page_size;
        size_t offset = row_idx % ColumnPage::page_size;
        return pages[page_idx].is_null(offset);
    }
};

struct ColumnBatch {

    std::vector<column_t> columns;
    size_t row_count{0};

    ColumnBatch() = default;

    explicit ColumnBatch(const std::vector<DataType>& column_types) 
    {
        columns.reserve(column_types.size());
        for (auto type : column_types) {
            columns.emplace_back(type);
        }
    }

    size_t num_rows() const { return row_count; }
    size_t num_columns() const { return columns.size(); }
    bool empty() const { return row_count == 0 || columns.empty(); }

    value_t value_at(size_t column_idx, size_t row_idx) const 
    {
        return columns[column_idx].value_at(row_idx);
    }

    void append_value(size_t column_idx, value_t value) 
    {
        columns[column_idx].append(value);
    }

    void append_null(size_t column_idx) 
    {
        columns[column_idx].append_null();
    }

    void increment_rows() { ++row_count; }

    void set_row_count(size_t count) { row_count = count; }
};

//Pull the logical output types out of (input_idx, type) tuples so we can size the batch
inline std::vector<DataType> column_batch_extract_types
(const std::vector<std::tuple<size_t, DataType>>& attrs) 
{
    std::vector<DataType> types;
    types.reserve(attrs.size());
    for (const auto& attr : attrs) {
        types.push_back(std::get<1>(attr));
    }
    return types;
}

inline ColumnBatch scan_to_column_batch
(const ColumnarTable& table, const std::vector<std::tuple<size_t, DataType>>& output_attrs, size_t table_id) 
{
    //presize destination columns to match the logical output schema
    ColumnBatch batch(column_batch_extract_types(output_attrs));

    if (output_attrs.empty()) {
        batch.set_row_count(table.num_rows);
        return batch;
    }

    for (size_t column_idx = 0; column_idx < output_attrs.size(); ++column_idx) {
        //map the logical column to the physical column in the input table
        size_t in_col_idx = std::get<0>(output_attrs[column_idx]);
        auto&  column = table.columns[in_col_idx];
        column_t& dest = batch.columns[column_idx];

        size_t row_idx = 0;
        for (size_t page_idx = 0; page_idx < column.pages.size(); ++page_idx) {
            auto* page = reinterpret_cast<uint8_t*>(column.pages[page_idx]->data);
            uint16_t num_rows = *reinterpret_cast<uint16_t*>(page);

            switch (column.type) {
            case DataType::INT32: {
                //int32 payload starting at offset 4, bitmap at end of page marks NULLs
                auto* data_begin = reinterpret_cast<int32_t*>(page + 4);
                size_t data_idx = 0;
                const uint8_t* bitmap = page + PAGE_SIZE - (num_rows + 7) / 8;
                for (uint16_t i = 0; i < num_rows; ++i) {
                    if (get_bitmap_vt(bitmap, i)) {
                        dest.append_int32(data_begin[data_idx++]);
                    } 
                    else {
                        dest.append_null();
                    }
                    ++row_idx;
                }
                break;
            }
            case DataType::VARCHAR: {
                //sentinel pages (0xFFFF/0xFFFE) denote long-string chunks
                if (num_rows == 0xffff) {
                    uint64_t ref = pack_string_ref(table_id, static_cast<uint8_t>(in_col_idx),
                        static_cast<uint32_t>(page_idx), 0);
                    dest.append_varchar(ref);
                    ++row_idx;
                    break;
                }
                if (num_rows == 0xfffe) {
                    break;
                }

                //normal page: offsets array followed by the character blob
                auto* offset = reinterpret_cast<uint16_t*>(page + 4);
                size_t data_idx = 0;
                const uint8_t* bitmap = page + PAGE_SIZE - (num_rows + 7) / 8;
                for (uint16_t i = 0; i < num_rows; ++i) {
                    if (get_bitmap_vt(bitmap, i)) {
                        uint16_t end_offset = offset[data_idx++];
                        uint64_t ref = pack_string_ref(table_id,
                            static_cast<uint8_t>(in_col_idx), static_cast<uint32_t>(page_idx),
                            end_offset);
                        dest.append_varchar(ref);
                    } 
                    else {
                        dest.append_null();
                    }
                    ++row_idx;
                }
                break;
            }
            default:
                throw std::runtime_error("scan_to_column_batch: unsupported type");
            }
        }

        if (row_idx != table.num_rows) {
            throw std::runtime_error("scan_to_column_batch: mismatched row count");
        }
    }

    batch.set_row_count(table.num_rows);
    return batch;
}

inline ColumnarTable build_columnar_from_batch
(const ColumnBatch& batch,const std::vector<DataType>& column_types, const std::vector<ColumnarTable>& inputs) 
{
    //rematerialize the batched value_t rows via the same writer pipeline used by scans
    ValueTColumnarBuilder builder(column_types, inputs);
    std::vector<value_t>  temp_row(column_types.size(), value_t::make_null());

    for (size_t row = 0; row < batch.row_count; ++row) {
        for (size_t col = 0; col < batch.columns.size(); ++col) {
            temp_row[col] = batch.columns[col].value_at(row);
        }
        builder.append_row(temp_row);
    }

    if (batch.columns.empty()) {
        for (size_t row = 0; row < batch.row_count; ++row) {
            builder.append_row({});
        }
    }

    return builder.finalize();
}
