#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <variant>
#include <stdexcept>
#include <plan.h>
#include <table.h>

// ------------------------------------------------------------
// Packed VARCHAR reference (within 62 payload bits)
// ------------------------------------------------------------
//
// Layout (54 bits total used for string refs):
// 
//  bits 61..50 : table_id   (12 bits)      $4,095$
//  bits 49..42 : column_id  ( 8 bits)      $255$
//  bits 41..24 : page_idx   (18 bits)      $262,143$
//  bits 23..8  : offset     (16 bits)      $65,535$
//  bits 7..0   : unused (must be zero) (works with value_t layout)
// ------------------------------------------------------------


//returns packed string reference as uint64_t
static inline 
uint64_t pack_string_ref(uint16_t table_id, uint8_t column_id, uint32_t page_idx, uint16_t offset) 
{
    uint64_t t = (uint64_t)table_id & 0x0FFFu;      // 12 bits
    uint64_t c = (uint64_t)column_id & 0x00FFu;     //  8 bits
    uint64_t p = (uint64_t)page_idx & 0x03FFFFu;    // 18 bits
    uint64_t o = (uint64_t)offset & 0x0FFFFu;       // 16 bits

    return (t << 42) | (c << 34) | (p << 16) | o;   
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
    uint64_t raw{0};                        //entire 64 bits

    value_type tag() const noexcept {           //0x3 unsigned long long 
        return (value_type)(raw & 0x3ull);      //extract lower 2 bits
    }

    bool is_null() const noexcept { return tag() == value_type::Null; }
    bool is_int32() const noexcept { return tag() == value_type::Int32; }
    bool is_varchar() const noexcept { return tag() == value_type::VarcharRef; }

    static value_t make_null() 
    {
        return value_t{0ull};                   //set to 0
    }

    static value_t make_int32(int32_t v) 
    {
        uint64_t payload = (uint64_t)(uint32_t)v;           //lower 32 bits
        uint64_t tag = (uint64_t)value_type::Int32;         //01 
        return value_t{ (payload << 2) | tag };             //shift left 2 and set tag     
    }

    static value_t make_varchar(uint64_t packed_ref) 
    {
        uint64_t tag = (uint64_t)value_type::VarcharRef;    //10
        return value_t{ (packed_ref << 2) | tag };          //shift left 2 and set tag
    }

    int32_t get_int32() const noexcept 
    {
        return (int32_t)(raw >> 2);     //conver to 32bit and shift right 2 to get original int32_t
    }

    uint64_t get_string_ref() const noexcept 
    {
        return raw >> 2;            //shift right 2 to get original packed string ref
    }
};

static_assert(sizeof(value_t) == 8, "value_t must be exactly 64 bits");

struct ColumnarTable;


//function used by the default bitmap implementation to get bit value
inline bool get_bitmap_vt(const uint8_t* bitmap, uint16_t idx) 
{
    auto byte_idx = idx / 8;
    auto bit      = idx % 8;
    return bitmap[byte_idx] & (1u << bit);
}


//function performs a table scan and return materialized rows as value_t
//similar to copy_scan in build_table.cpp but returns value_t instead of Data
inline std::vector<std::vector<value_t>> copy_scan_vt(
    const ColumnarTable& table, 
    const std::vector<std::tuple<size_t, DataType>>& output_attrs,
    size_t table_id) 
{
    namespace views = ranges::views;
    std::vector<std::vector<value_t>> results(
        table.num_rows, 
        std::vector<value_t>(output_attrs.size(), value_t::make_null()));       //initialize all to null

    for (size_t column_idx = 0; column_idx < output_attrs.size(); ++column_idx) {

        size_t in_col_idx = std::get<0>(output_attrs[column_idx]);
        auto& column = table.columns[in_col_idx];

        size_t row_idx = 0;
        for (size_t page_idx = 0; page_idx < column.pages.size(); ++page_idx) {

            auto* page = reinterpret_cast<uint8_t*>(column.pages[page_idx]->data);
            uint16_t num_rows = *reinterpret_cast<uint16_t*>(page);             //num_rows at offset 0
            uint16_t num_non_nulls = *reinterpret_cast<uint16_t*>(page + 2);    //num_non_nulls at offset 2
            const uint8_t* bitmap = (page + PAGE_SIZE - (num_rows + 7) / 8);    //bitmap at end of page

            switch (column.type) {

                case DataType::INT32: {

                    int32_t* data_begin = reinterpret_cast<int32_t*>(page + 4);     //data begins at offset 4
                    size_t data_idx = 0;
                    
                    for (uint16_t i = 0; i < num_rows; ++i) {
                        if (get_bitmap_vt(bitmap, i)) {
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
                    if (num_rows == 0xffff) {       //means this page holds a single long string

                        uint64_t ref = 
                        pack_string_ref(table_id, (uint8_t)in_col_idx, (uint32_t)page_idx, 0);
                        results[row_idx++][column_idx] = value_t::make_varchar(ref);
                        break;
                    }
                    if (num_rows == 0xfffe) {
                        //continuation of long string — no new row
                        break;
                    }

                    //normal varchar page
                    uint16_t* offset = reinterpret_cast<uint16_t*>(page + 4);       //char begins at offset 4
                    size_t data_idx = 0;
                    
                    for (uint16_t i = 0; i < num_rows; ++i) {
                        if (get_bitmap_vt(bitmap, i)) {
                            uint16_t end_offset = offset[data_idx++];       //end offset for string
                            uint64_t ref = 
                            pack_string_ref(table_id, (uint8_t)in_col_idx, (uint32_t)page_idx, end_offset);
                            results[row_idx++][column_idx] = value_t::make_varchar(ref);
                        }
                        else {
                            ++row_idx;
                        }
                    }
                    break;
                } 
                default: 
                    throw std::runtime_error("Unsupported type in copy_scan_vt");  
            }
        }
    }

    return results;
}


//decoder for the string reference packed in uint64_t
static inline void unpack_string_ref
(uint64_t packed_ref, uint16_t& table_id, uint8_t& column_id, uint32_t& page_idx, uint16_t& offset) 
{
    table_id   = (packed_ref >> 42) & 0x0FFFu;        //12 bits
    column_id  = (packed_ref >> 34) & 0x00FFu;        // 8 bits
    page_idx   = (packed_ref >> 16) & 0x03FFFFu;      //18 bits
    offset     = packed_ref & 0x0FFFFu;               //16 bits
}

//function to convert packed string reference to actual string (from value_t to string) 
//helper function to ensure that encode and decode are consistent
static inline std::string materialize_string(const ColumnarTable& table, uint64_t packed_ref) 
{
    uint16_t table_id;
    uint8_t column_id;
    uint32_t page_idx;
    uint16_t offset;
    unpack_string_ref(packed_ref, table_id, column_id, page_idx, offset);

    if (column_id >= table.columns.size()) {
        throw std::runtime_error("materialize_string: column_id out of range");
    }

    auto &col = table.columns[column_id];
    if (page_idx >= col.pages.size()) {
        throw std::runtime_error("materialize_string: page_idx out of range");
    }

    //pointer to page data
    uint8_t* page = reinterpret_cast<uint8_t*>(col.pages[page_idx]->data);
    uint16_t num_rows = *reinterpret_cast<uint16_t*>(page);

    //CASE A: long-string pages (first page)
    if (num_rows == 0xFFFF) {

        std::string out;            //string to return for long pages
        uint32_t cur = page_idx;
        while (cur < col.pages.size()) {

            const uint8_t* cur_page = reinterpret_cast<uint8_t*>(col.pages[cur]->data);
            uint16_t cur_nr = *reinterpret_cast<const uint16_t*>(cur_page);

            if (cur_nr != 0xFFFF && cur_nr != 0xFFFE) break;

            uint16_t num_chars = *reinterpret_cast<const uint16_t*>(cur_page + 2);
            const char* data_begin = reinterpret_cast<const char*>(cur_page + 4);
            out.append(data_begin, num_chars);

            //if this page is 0xFFFF (first), the next may be 0xFFFE continuation
            //if this page is 0xFFFE (continuation), we continue until a page that is not 0xFFFE
            ++cur;
            if (cur < col.pages.size()) {
                //if next page is not continuation, we still stop after appending; loop will break on next iteration if needed
                const uint8_t* nextp = reinterpret_cast<const uint8_t*>(col.pages[cur]->data);
                uint16_t next_nr = *reinterpret_cast<const uint16_t*>(nextp);
                if (next_nr != 0xFFFE) {
                    //We appended only the first page; if next is not continuation, stop
                    //(loop will check cur's page on next iteration; but we already incremented cur; break)
                    //But safer: continue loop and let while condition break if not 0xFFFF/0xFFFE
                    ;
                }
            }
        }
        return out;
    }

    //CASE B: Normal VARCHAR page
    uint16_t num_non_null = *reinterpret_cast<const uint16_t*>(page + 2);
    const uint16_t* offsets = reinterpret_cast<uint16_t*>(page + 4);
    const char* char_begin = reinterpret_cast<const char*>(page + 4 + num_non_null * 2);

    //offset stored in packed_ref is *end_offset* relative to char_begin (as used in copy_scan_vt)
    uint16_t end_offset = offset;
    //find the index k such that offsets[k] == end_offset
    ssize_t found_k = -1;
    for (uint16_t k = 0; k < num_non_null; ++k) {
        if (offsets[k] == end_offset) {
            found_k = k;            //choose the last occurrence; handles zero-length strings
        }
    }

    if (found_k < 0) {
        throw std::runtime_error("materialize_string: offset not found in offsets array");
    }
    
    uint16_t start_offset = (found_k == 0) ? 0 : offsets[found_k - 1];
    uint16_t str_length = (uint16_t)(end_offset - start_offset);
    return std::string(char_begin + start_offset, str_length);
}

//Functions and structs to help build ColumnarTable from value_t rows
//for int32
struct ValueTInt32Writer {

    ColumnInserter<int32_t> inserter;

    explicit ValueTInt32Writer(Column& column): inserter(column) {}

    void append(const value_t& val) 
    {
        if (val.is_null()) {
            inserter.insert_null();
            return;
        }
        if (!val.is_int32()) {
            throw std::runtime_error("ValueTInt32Writer: expected INT32");
        }
        inserter.insert(val.get_int32());
    }

    void finalize() { inserter.finalize(); }            //save page from column inserter functon
};


//for varchar
struct ValueTVarcharWriter {

    ColumnInserter<std::string> inserter;
    const std::vector<ColumnarTable>& inputs;

    ValueTVarcharWriter(Column& column, const std::vector<ColumnarTable>& inputs): inserter(column), inputs(inputs) {}

    void append(const value_t& val) 
    {
        if (val.is_null()) {
            inserter.insert_null();
            return;
        }
        if (!val.is_varchar()) {
            throw std::runtime_error("ValueTVarcharWriter: expected VARCHAR");
        }
        uint64_t packed_ref = val.get_string_ref();
        uint16_t table_id;
        uint8_t column_id;
        uint32_t page_idx;
        uint16_t offset;
        unpack_string_ref(packed_ref, table_id, column_id, page_idx, offset);
        (void)column_id;
        (void)page_idx;
        (void)offset;
        if (table_id >= inputs.size()) {
            throw std::runtime_error("ValueTVarcharWriter: table_id out of range");
        }
        std::string materialized = materialize_string(inputs[table_id], packed_ref);
        inserter.insert(materialized);
    }

    void finalize() { inserter.finalize(); }        //save page from column inserter functon
};

using ValueTWriter = std::variant<ValueTInt32Writer, ValueTVarcharWriter>;

struct ValueTColumnarBuilder {

    ColumnarTable table;
    std::vector<ValueTWriter> writers;
    const std::vector<ColumnarTable>& inputs;
    size_t row_count{0};

    ValueTColumnarBuilder(const std::vector<DataType>& column_types,
        const std::vector<ColumnarTable>&              inputs)
    : inputs(inputs) 
    {
        table.columns.reserve(column_types.size());
        writers.reserve(column_types.size());
        for (auto type: column_types) {
            table.columns.emplace_back(type);
            Column& column = table.columns.back();
            switch (type) {
            case DataType::INT32:
                writers.emplace_back(std::in_place_type<ValueTInt32Writer>, column);
                break;
            case DataType::VARCHAR:
                writers.emplace_back(std::in_place_type<ValueTVarcharWriter>, column, this->inputs);
                break;
            default:
                throw std::runtime_error("ValueTColumnarBuilder: unsupported DataType");
            }
        }
    }

    void append_row(const std::vector<value_t>& row) 
    {
        if (row.size() != writers.size()) {
            throw std::runtime_error("ValueTColumnarBuilder: row width mismatch");
        }
        for (size_t idx = 0; idx < writers.size(); ++idx) {
            std::visit([&](auto& writer) { writer.append(row[idx]); }, writers[idx]);
        }
        ++row_count;
    }

    ColumnarTable finalize() 
    {
        for (auto& writer: writers) {
            std::visit([](auto& concrete) { concrete.finalize(); }, writer);
        }
        table.num_rows = row_count;
        return std::move(table);
    }
};

inline ColumnarTable build_columnar_from_value_t(
    const std::vector<std::vector<value_t>>& rows,
    const std::vector<DataType>& column_types,
    const std::vector<ColumnarTable>& inputs) 
{
    ValueTColumnarBuilder builder(column_types, inputs);
    for (const auto& row: rows) {
        builder.append_row(row);
    }
    return builder.finalize();
}



//functions to test thge conversion between value_t and Data
//value_t to variant Data conversion (dont use it anymore)
// inline std::vector<std::vector<Data>> value_t_to_variant
// (const std::vector<std::vector<value_t>>& input, const ColumnarTable& table)
// {
//     std::vector<std::vector<Data>> results;
//     results.reserve(input.size());

//     for (const auto& row: input) {
//         std::vector<Data> new_row;
//         new_row.reserve(row.size());
//         for (const auto& val: row) {
//             if (val.is_null()) {
//                 new_row.emplace_back(std::monostate{});
//             }
//             else if (val.is_int32()) {
//                 new_row.emplace_back(val.get_int32());
//             }
//             else if (val.is_varchar()) {
//                 uint64_t packed_ref = val.get_string_ref();
//                 std::string str = materialize_string(table, packed_ref);
//                 new_row.emplace_back(std::move(str));
//             }
//             else {
//                 throw std::runtime_error("value_t_to_variant: unknown value_type");
//             }
//         }
//         results.push_back(std::move(new_row));
//     }
//     return results;
// }

//no longer needed 
// static std::vector<std::vector<Data>> value_t_rows_to_Data
// (const ExecuteResultVt& rows, const std::vector<ColumnarTable>& inputs)
// {
//     std::vector<std::vector<Data>> materialized;
//     materialized.reserve(rows.size());

//     for (const auto& row : rows) {
//         std::vector<Data> converted;
//         converted.reserve(row.size());
//         for (const auto& val : row) {
//             if (val.is_null()) {
//                 converted.emplace_back(std::monostate{});
//             }
//             else if (val.is_int32()) {
//                 converted.emplace_back(val.get_int32());
//             }
//             else if (val.is_varchar()) {
//                 uint64_t packed_ref = val.get_string_ref();
//                 uint16_t table_id;
//                 uint8_t column_id;
//                 uint32_t page_idx;
//                 uint16_t offset;
//                 unpack_string_ref(packed_ref, table_id, column_id, page_idx, offset);
//                 (void)column_id;
//                 (void)page_idx;
//                 (void)offset;
//                 if (table_id >= inputs.size()) {
//                     throw std::runtime_error("value_t_rows_to_data: table_id out of range");
//                 }
//                 std::string str = materialize_string(inputs[table_id], packed_ref);
//                 converted.emplace_back(std::move(str));
//             }
//             else {
//                 throw std::runtime_error("value_t_rows_to_data: unsupported value_t tag");
//             }
//         }
//         materialized.push_back(std::move(converted));
//     }

//     return materialized;
// }