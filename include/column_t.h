#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
#include <stdexcept>
#include <tuple>
#include <algorithm>

#include "plan.h"
#include "value_t.h"

struct Page;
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

    const std::vector<Page*>* ref_pages{nullptr}; //pointer to external pages in reference mode
    size_t ref_capacity{0};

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
        page->count++;
        total_rows++;
    }

    void append_int32(int32_t v) { append(value_t::make_int32(v)); }

    void append_varchar(uint64_t packed_ref) { append(value_t::make_varchar(packed_ref)); }

    void append_null() { append(value_t::make_null()); }

    value_t value_at(size_t row_idx) const 
    {
        if (ref_pages) {
            //reference mode true
            size_t page_idx = row_idx / ref_capacity;
            size_t offset = row_idx % ref_capacity;
            
            //access in  raw data. 
            //in table.h: header 4 bytes, then int32 data.
            auto* raw_page = reinterpret_cast<uint8_t*>((*ref_pages)[page_idx]);
            auto* data = reinterpret_cast<int32_t*>(raw_page + 4);  //cast as array with int32
            
            return value_t::make_int32(data[offset]); //return value_t
        }    
        size_t page_idx = row_idx / ColumnPage::page_size;
        size_t offset = row_idx % ColumnPage::page_size;
        return pages[page_idx].data[offset];
    }

    bool is_null_row(size_t row_idx) const 
    {
        if (ref_pages) {
            return false; 
        }
        size_t page_idx = row_idx / ColumnPage::page_size;
        size_t offset = row_idx % ColumnPage::page_size;
        return pages[page_idx].is_null(offset);
    }
    
    //helper function to set the reference mode
    void set_reference(const std::vector<Page*>* source_pages, size_t capacity, size_t rows) {
        ref_pages = source_pages;
        ref_capacity = capacity;
        total_rows = rows;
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
    ColumnBatch batch(column_batch_extract_types(output_attrs));

    if (output_attrs.empty()) {
        batch.set_row_count(table.num_rows);
        return batch;
    }

    for (size_t column_idx = 0; column_idx < output_attrs.size(); ++column_idx) {
        size_t in_col_idx = std::get<0>(output_attrs[column_idx]);
        auto&  column = table.columns[in_col_idx];
        column_t& dest = batch.columns[column_idx];

        //if the column is INT32 and we have pages 
        if (column.type == DataType::INT32 && !column.pages.empty()) {
            bool has_nulls = false;
            size_t capacity = 0;

            //scan all pages to check for nulls
            for (auto* p : column.pages) {
                auto* raw_data = reinterpret_cast<uint8_t*>(p->data);
                uint16_t n_rows = *reinterpret_cast<uint16_t*>(raw_data); //first 2 bytes: number of rows
                uint16_t n_non_null = *reinterpret_cast<uint16_t*>(raw_data + 2); //next 2 bytes: number of non-nulls

                if (capacity == 0 && n_rows > 0) capacity = n_rows; // 
                //if any page has nulls, we cannot do zero-copy
                if (n_rows != n_non_null) {
                    has_nulls = true;
                    break;
                }
            }

            //if the column is clean -> Zero Copy
            if (!has_nulls) {
        
                dest.set_reference(&column.pages, capacity, table.num_rows);
                continue; 
            }
        }
        size_t row_idx = 0;
        for (size_t page_idx = 0; page_idx < column.pages.size(); ++page_idx) {
            auto* page = reinterpret_cast<uint8_t*>(column.pages[page_idx]->data);
            uint16_t num_rows = *reinterpret_cast<uint16_t*>(page);

            switch (column.type) {
            case DataType::INT32: {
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
                auto* offset = reinterpret_cast<uint16_t*>(page + 4);
                size_t data_idx = 0;
                const uint8_t* bitmap = page + PAGE_SIZE - (num_rows + 7) / 8;
                for (uint16_t i = 0; i < num_rows; ++i) {
                    if (get_bitmap_vt(bitmap, i)) {
                        // Store data_idx (index k) instead of end_offset for O(1) materialize
                        uint64_t ref = pack_string_ref(table_id,
                            static_cast<uint8_t>(in_col_idx), static_cast<uint32_t>(page_idx),
                            static_cast<uint16_t>(data_idx));
                        data_idx++;  // increment after using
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
    //column by column processing for better cache locality and less overhead
    ColumnarTable table;
    table.num_rows = batch.row_count;
    table.columns.reserve(column_types.size());
    
    if (batch.columns.empty() || batch.row_count == 0) {
        for (auto type : column_types) {
            table.columns.emplace_back(type);
        }
        return table;
    }
    
    size_t num_cols = column_types.size();
    size_t num_rows = batch.row_count;
    
    for (size_t col = 0; col < num_cols; ++col) {
        table.columns.emplace_back(column_types[col]);
        Column& out_column = table.columns.back();
        const column_t& src_col = batch.columns[col];
        
        switch (column_types[col]) {
        case DataType::INT32: {
            ColumnInserter<int32_t> inserter(out_column);
            
            if (src_col.ref_pages) {
                //reference mode - batch per page to avoid division per row
                size_t capacity = src_col.ref_capacity;
                size_t row = 0;
                for (size_t p = 0; p < src_col.ref_pages->size() && row < num_rows; ++p) {
                    auto* raw_page = reinterpret_cast<uint8_t*>((*src_col.ref_pages)[p]);
                    auto* data = reinterpret_cast<int32_t*>(raw_page + 4);
                    size_t count = std::min(capacity, num_rows - row);
                    for (size_t i = 0; i < count; ++i) {
                        inserter.insert(data[i]);
                    }
                    row += count;
                }
            }
            else {
                //ColumnPage mode - iterate pages directly for cache locality
                size_t row = 0;
                for (size_t p = 0; p < src_col.pages.size() && row < num_rows; ++p) {
                    const ColumnPage& page = src_col.pages[p];
                    size_t count = std::min((size_t)page.count, num_rows - row);
                    for (size_t i = 0; i < count; ++i) {
                        value_t val = page.data[i];
                        if (val.is_null()) {
                            inserter.insert_null();
                        } else {
                            inserter.insert(val.get_int32());
                        }
                        ++row;
                    }
                }
            }
            inserter.finalize();
            break;
        }
        case DataType::VARCHAR: {
            ColumnInserter<std::string> inserter(out_column);
            
            //columnPage mode - iterate pages directly
            size_t row = 0;
            for (size_t p = 0; p < src_col.pages.size() && row < num_rows; ++p) {
                const ColumnPage& page = src_col.pages[p];
                size_t count = std::min((size_t)page.count, num_rows - row);
                for (size_t i = 0; i < count; ++i) {
                    value_t val = page.data[i];
                    if (val.is_null()) {
                        inserter.insert_null();
                    } else {
                        uint64_t packed_ref = val.get_string_ref();
                        uint16_t table_id;
                        uint8_t column_id;
                        uint32_t page_idx;
                        uint16_t offset;
                        unpack_string_ref(packed_ref, table_id, column_id, page_idx, offset);
                        std::string materialized = materialize_string(inputs[table_id], packed_ref);
                        inserter.insert(materialized);
                    }
                    ++row;
                }
            }
            inserter.finalize();
            break;
        }
        default:
            throw std::runtime_error("build_columnar_from_batch: unsupported type");
        }
    }
    
    return table;
}
