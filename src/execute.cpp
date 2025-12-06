#include <hardware.h>
#include <plan.h>
#include <table.h>
#include <hash_robin.h>
#include <hash_cuckoo.h>
#include <hash_hopscotch.h>
#include <hashes.h>
#include <value_t.h>
#include <column_t.h>
#include <type_traits>

namespace Contest {

using ExecuteResult = std::vector<std::vector<Data>>;

ExecuteResult execute_impl(const Plan& plan, size_t node_idx);

struct JoinAlgorithm {
    bool                                             build_left;
    ExecuteResult&                                   left;
    ExecuteResult&                                   right;
    ExecuteResult&                                   results;
    size_t                                           left_col, right_col;
    const std::vector<std::tuple<size_t, DataType>>& output_attrs; 

    template <class T>
    auto run() {
        namespace views = ranges::views;
        size_t expected = build_left ? left.size() : right.size();
        size_t capacity = next_power_of_two(static_cast<size_t>(expected / 0.6));
        
        #if defined(HASH_CUCKOO)
            CuckooHash<T, std::vector<size_t>> hash_table(capacity);
        #elif defined(HASH_ROBIN)
            RobinHoodHash<T, std::vector<size_t>> hash_table(capacity);
        #elif defined(HASH_HOPSCOTCH)
            HopscotchHash<T, std::vector<size_t>> hash_table(capacity);
        #elif defined(HASH_STD)
            std::unordered_map<T, std::vector<size_t>> hash_table;
        #endif


        if (build_left) {
            for (auto&& [idx, record]: left | views::enumerate) {
                std::visit(
                    [&hash_table, idx = idx](const auto& key) {
                        using Tk = std::decay_t<decltype(key)>;
                        if constexpr (std::is_same_v<Tk, T>) {
                            if (auto itr = hash_table.find(key); itr == hash_table.end()) {
                                hash_table.emplace(key, std::vector<size_t>(1, idx));
                            } else {
                                itr->second.push_back(idx);
                            }
                        } else if constexpr (not std::is_same_v<Tk, std::monostate>) {
                            throw std::runtime_error("wrong type of field");
                        }
                    },
                    record[left_col]);
            }
            for (auto& right_record: right) {
                std::visit(
                    [&](const auto& key) {
                        using Tk = std::decay_t<decltype(key)>;
                        if constexpr (std::is_same_v<Tk, T>) {
                            if (auto itr = hash_table.find(key); itr != hash_table.end()) {
                                for (auto left_idx: itr->second) {
                                    auto&             left_record = left[left_idx];
                                    std::vector<Data> new_record;
                                    new_record.reserve(output_attrs.size());
                                    for (auto [col_idx, _]: output_attrs) {
                                        if (col_idx < left_record.size()) {
                                            new_record.emplace_back(left_record[col_idx]);
                                        } else {
                                            new_record.emplace_back(
                                                right_record[col_idx - left_record.size()]);
                                        }
                                    }
                                    results.emplace_back(std::move(new_record));
                                }
                            }
                        } else if constexpr (not std::is_same_v<Tk, std::monostate>) {
                            throw std::runtime_error("wrong type of field");
                        }
                    },
                    right_record[right_col]);
            }
        } else {
            for (auto&& [idx, record]: right | views::enumerate) {
                std::visit(
                    [&hash_table, idx = idx](const auto& key) {
                        using Tk = std::decay_t<decltype(key)>;
                        if constexpr (std::is_same_v<Tk, T>) {
                            if (auto itr = hash_table.find(key); itr == hash_table.end()) {
                                hash_table.emplace(key, std::vector<size_t>(1, idx));
                            } else {
                                itr->second.push_back(idx);
                            }
                        } else if constexpr (not std::is_same_v<Tk, std::monostate>) {
                            throw std::runtime_error("wrong type of field");
                        }
                    },
                    record[right_col]);
            }
            for (auto& left_record: left) {
                std::visit(
                    [&](const auto& key) {
                        using Tk = std::decay_t<decltype(key)>;
                        if constexpr (std::is_same_v<Tk, T>) {
                            if (auto itr = hash_table.find(key); itr != hash_table.end()) {
                                for (auto right_idx: itr->second) {
                                    auto&             right_record = right[right_idx];
                                    std::vector<Data> new_record;
                                    new_record.reserve(output_attrs.size());
                                    for (auto [col_idx, _]: output_attrs) {
                                        if (col_idx < left_record.size()) {
                                            new_record.emplace_back(left_record[col_idx]);
                                        } else {
                                            new_record.emplace_back(
                                                right_record[col_idx - left_record.size()]);
                                        }
                                    }
                                    results.emplace_back(std::move(new_record));
                                }
                            }
                        } else if constexpr (not std::is_same_v<Tk, std::monostate>) {
                            throw std::runtime_error("wrong type of field");
                        }
                    },
                    left_record[left_col]);
            }
        }
    }
};

ExecuteResult execute_hash_join(const Plan&          plan,
    const JoinNode&                                  join,
    const std::vector<std::tuple<size_t, DataType>>& output_attrs) {
    auto                           left_idx    = join.left;
    auto                           right_idx   = join.right;
    auto&                          left_node   = plan.nodes[left_idx];
    auto&                          right_node  = plan.nodes[right_idx];
    auto&                          left_types  = left_node.output_attrs;
    auto&                          right_types = right_node.output_attrs;
    auto                           left        = execute_impl(plan, left_idx);
    auto                           right       = execute_impl(plan, right_idx);
    std::vector<std::vector<Data>> results;

    JoinAlgorithm join_algorithm{.build_left = join.build_left,
        .left                                = left,
        .right                               = right,
        .results                             = results,
        .left_col                            = join.left_attr,
        .right_col                           = join.right_attr,
        .output_attrs                        = output_attrs};
    if (join.build_left) {
        switch (std::get<1>(left_types[join.left_attr])) {
        case DataType::INT32:   join_algorithm.run<int32_t>(); break;
        case DataType::INT64:   join_algorithm.run<int64_t>(); break;
        case DataType::FP64:    join_algorithm.run<double>(); break;
        case DataType::VARCHAR: join_algorithm.run<std::string>(); break;
        }
    } else {
        switch (std::get<1>(right_types[join.right_attr])) {
        case DataType::INT32:   join_algorithm.run<int32_t>(); break;
        case DataType::INT64:   join_algorithm.run<int64_t>(); break;
        case DataType::FP64:    join_algorithm.run<double>(); break;
        case DataType::VARCHAR: join_algorithm.run<std::string>(); break;
        }
    }

    return results;
}

ExecuteResult execute_scan(const Plan&               plan,
    const ScanNode&                                  scan,
    const std::vector<std::tuple<size_t, DataType>>& output_attrs) {
    auto                           table_id = scan.base_table_id;
    auto&                          input    = plan.inputs[table_id];

    //auto vt_rows = copy_scan_vt(input, output_attrs, table_id);
    //return value_t_to_variant(vt_rows, input);
    return Table::copy_scan(input, output_attrs);
}

ExecuteResult execute_impl(const Plan& plan, size_t node_idx) {
    auto& node = plan.nodes[node_idx];
    return std::visit(
        [&](const auto& value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, JoinNode>) {
                return execute_hash_join(plan, value, node.output_attrs);
            } else {
                return execute_scan(plan, value, node.output_attrs);
            }
        },
        node.data);
}

// ColumnarTable execute(const Plan& plan, [[maybe_unused]] void* context) {
//     namespace views = ranges::views;
//     auto ret        = execute_impl(plan, plan.root);
//     auto ret_types  = plan.nodes[plan.root].output_attrs
//                    | views::transform([](const auto& v) { return std::get<1>(v); })
//                    | ranges::to<std::vector<DataType>>();
//     Table table{std::move(ret), std::move(ret_types)};
//     return table.to_columnar();
// }

void* build_context() {
    return nullptr;
}

void destroy_context([[maybe_unused]] void* context) {}

 // new namespace contest


using ExecuteResultVt = std::vector<std::vector<value_t>>;
ExecuteResultVt execute_impl_vt(const Plan& plan, size_t node_idx);

struct JoinAlgorithmVt {
    bool build_left;
    ExecuteResultVt& left;
    ExecuteResultVt& right;
    ExecuteResultVt& results;
    size_t left_col, right_col;
    const std::vector<std::tuple<size_t, DataType>>& output_attrs;

    void run_int32() {
        const auto& build_side = build_left ? left : right;
        const auto& probe_side = build_left ? right : left;
        const size_t build_key_idx = build_left ? left_col : right_col;
        const size_t probe_key_idx = build_left ? right_col : left_col;

        size_t expected = build_side.size();
        size_t capacity = next_power_of_two(static_cast<size_t>(expected / 0.6));

        #if defined(HASH_CUCKOO)
            CuckooHash<int32_t, std::vector<size_t>> hash_table(capacity);
        #elif defined(HASH_ROBIN)
            RobinHoodHash<int32_t, std::vector<size_t>> hash_table(capacity);
        #elif defined(HASH_HOPSCOTCH)
            HopscotchHash<int32_t, std::vector<size_t>> hash_table(capacity);
        #elif defined(HASH_STD)
            std::unordered_map<int32_t, std::vector<size_t>> hash_table;
            hash_table.reserve(build_side.size() * 2 + 1);
        #else
            std::unordered_map<int32_t, std::vector<size_t>> hash_table;
            hash_table.reserve(build_side.size() * 2 + 1);
        #endif

        auto extract_key = [](const std::vector<value_t>& row, size_t idx, int32_t& out) {
            if (idx >= row.size()) {
                throw std::runtime_error("Join key index out of range");
            }
            const value_t& key_val = row[idx];
            if (!key_val.is_int32()) {
                return false; // treat NULL / VARCHAR as no join match
            }
            out = key_val.get_int32();
            return true;
        };

        // Build phase
        for (size_t idx = 0; idx < build_side.size(); ++idx) {
            int32_t key;
            if (!extract_key(build_side[idx], build_key_idx, key)) {
                continue;
            }
            auto existing = hash_table.find(key);
            if (existing == hash_table.end()) {
                hash_table.emplace(key, std::vector<size_t>{idx});
            } else {
                existing->second.push_back(idx);
            }
        }

        // Probe phase
        for (size_t probe_idx = 0; probe_idx < probe_side.size(); ++probe_idx) {
            int32_t key;
            if (!extract_key(probe_side[probe_idx], probe_key_idx, key)) {
                continue;
            }
            auto it = hash_table.find(key);
            if (it == hash_table.end()) {
                continue;
            }
            for (size_t build_idx : it->second) {
                size_t left_idx = build_left ? build_idx : probe_idx;
                size_t right_idx = build_left ? probe_idx : build_idx;
                const auto& left_row = left[left_idx];
                const auto& right_row = right[right_idx];

                std::vector<value_t> new_row;
                new_row.reserve(output_attrs.size());
                for (auto [col_idx, _] : output_attrs) {
                    if (col_idx < left_row.size()) {
                        new_row.push_back(left_row[col_idx]);
                    } else {
                        new_row.push_back(right_row[col_idx - left_row.size()]);
                    }
                }
                results.push_back(std::move(new_row));
            }
        }
    }
};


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

ExecuteResultVt execute_hash_join_vt
(const Plan& plan, const JoinNode& join, const std::vector<std::tuple<size_t, DataType>>& output_attrs)
{
    auto left_idx  = join.left;
    auto right_idx = join.right;

    auto left  = execute_impl_vt(plan, left_idx);
    auto right = execute_impl_vt(plan, right_idx);

    ExecuteResultVt results;
    JoinAlgorithmVt join_algo{
        .build_left = join.build_left,
        .left = left,
        .right = right,
        .results = results,
        .left_col = join.left_attr,
        .right_col = join.right_attr,
        .output_attrs = output_attrs
    };

    join_algo.run_int32();
    return results;
}


ExecuteResultVt execute_scan_vt
(const Plan& plan, const ScanNode& scan, std::vector<std::tuple<size_t, DataType>> output_attrs) 
{
    auto                           table_id = scan.base_table_id;
    auto&                          input    = plan.inputs[table_id];

    return copy_scan_vt(input, output_attrs, table_id);
}


ExecuteResultVt execute_impl_vt(const Plan& plan, size_t node_idx) 
{
    auto& node = plan.nodes[node_idx];
    return std::visit(
        [&](const auto& n) -> ExecuteResultVt {
            using T = std::decay_t<decltype(n)>;
            if constexpr (std::is_same_v<T, ScanNode>) {
                return execute_scan_vt(plan, n, node.output_attrs);
            } else if constexpr (std::is_same_v<T, JoinNode>) {
                return execute_hash_join_vt(plan, n, node.output_attrs);
            } 
        },
        node.data
    );
}

//execute for vt
// ColumnarTable execute(const Plan& plan, [[maybe_unused]] void* context) 
// {
//     ExecuteResultVt result_vt = execute_impl_vt(plan, plan.root);

//     namespace views = ranges::views;
//     auto result_types = plan.nodes[plan.root].output_attrs
//         | views::transform([](const auto& attr) { return std::get<1>(attr); })
//         | ranges::to<std::vector<DataType>>();

//     //previsous code to test the decode and encode from the value_t to Data and back
//     //auto materialized_rows = value_t_rows_to_Data(result_vt, plan.inputs);
//     //Table table{std::move(materialized_rows), std::move(result_types)};
//     //return table.to_columnar();
//     return build_columnar_from_value_t(result_vt, result_types, plan.inputs);
// }

std::vector<DataType> extract_types(const std::vector<std::tuple<size_t, DataType>>& attrs) {
    std::vector<DataType> types;
    types.reserve(attrs.size());
    for (const auto& attr : attrs) {
        types.push_back(std::get<1>(attr));
    }
    return types;
}

ColumnBatch scan_to_column_batch(const ColumnarTable& table,
    const std::vector<std::tuple<size_t, DataType>>& output_attrs,
    size_t                                           table_id) {
    ColumnBatch batch(extract_types(output_attrs));

    if (output_attrs.empty()) {
        batch.set_row_count(table.num_rows);
        return batch;
    }

    for (size_t column_idx = 0; column_idx < output_attrs.size(); ++column_idx) {
        size_t in_col_idx = std::get<0>(output_attrs[column_idx]);
        auto&  column     = table.columns[in_col_idx];
        column_t& dest    = batch.columns[column_idx];

        size_t row_idx = 0;
        for (size_t page_idx = 0; page_idx < column.pages.size(); ++page_idx) {
            auto* page = reinterpret_cast<uint8_t*>(column.pages[page_idx]->data);
            uint16_t num_rows = *reinterpret_cast<uint16_t*>(page);

            switch (column.type) {
            case DataType::INT32: {
                auto*          data_begin = reinterpret_cast<int32_t*>(page + 4);
                size_t         data_idx   = 0;
                const uint8_t* bitmap     = page + PAGE_SIZE - (num_rows + 7) / 8;
                for (uint16_t i = 0; i < num_rows; ++i) {
                    if (get_bitmap_vt(bitmap, i)) {
                        dest.append_int32(data_begin[data_idx++]);
                    } else {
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

                auto*          offset   = reinterpret_cast<uint16_t*>(page + 4);
                size_t         data_idx = 0;
                const uint8_t* bitmap   = page + PAGE_SIZE - (num_rows + 7) / 8;
                for (uint16_t i = 0; i < num_rows; ++i) {
                    if (get_bitmap_vt(bitmap, i)) {
                        uint16_t end_offset = offset[data_idx++];
                        uint64_t ref        = pack_string_ref(table_id,
                            static_cast<uint8_t>(in_col_idx), static_cast<uint32_t>(page_idx),
                            end_offset);
                        dest.append_varchar(ref);
                    } else {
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

ColumnarTable build_columnar_from_batch(const ColumnBatch& batch,
    const std::vector<DataType>&                           column_types,
    const std::vector<ColumnarTable>&                      inputs) {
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


ColumnBatch execute_impl_columns(const Plan& plan, size_t node_idx);

struct JoinAlgorithmColumns {
    bool build_left;
    ColumnBatch& left;
    ColumnBatch& right;
    ColumnBatch& results;
    size_t left_col;
    size_t right_col;
    const std::vector<std::tuple<size_t, DataType>>& output_attrs;

    void run_int32() {
        const ColumnBatch& build_batch = build_left ? left : right;
        const ColumnBatch& probe_batch = build_left ? right : left;
        const size_t       build_key_idx = build_left ? left_col : right_col;
        const size_t       probe_key_idx = build_left ? right_col : left_col;

        size_t expected = build_batch.row_count ? build_batch.row_count : 1;
        size_t capacity = next_power_of_two(static_cast<size_t>(expected / 0.6));

        #if defined(HASH_CUCKOO)
            CuckooHash<int32_t, std::vector<size_t>> hash_table(capacity);
        #elif defined(HASH_ROBIN)
            RobinHoodHash<int32_t, std::vector<size_t>> hash_table(capacity);
        #elif defined(HASH_HOPSCOTCH)
            HopscotchHash<int32_t, std::vector<size_t>> hash_table(capacity);
        #elif defined(HASH_STD)
            std::unordered_map<int32_t, std::vector<size_t>> hash_table;
            hash_table.reserve(build_batch.row_count * 2 + 1);
        #else
            std::unordered_map<int32_t, std::vector<size_t>> hash_table;
            hash_table.reserve(build_batch.row_count * 2 + 1);
        #endif

        const column_t& build_key_col = build_batch.columns[build_key_idx];
        const column_t& probe_key_col = probe_batch.columns[probe_key_idx];

        for (size_t idx = 0; idx < build_batch.row_count; ++idx) {
            value_t key_val = build_key_col.value_at(idx);
            if (!key_val.is_int32()) {
                continue;
            }
            int32_t key = key_val.get_int32();
            auto     existing = hash_table.find(key);
            if (existing == hash_table.end()) {
                hash_table.emplace(key, std::vector<size_t>{idx});
            } else {
                existing->second.push_back(idx);
            }
        }

        size_t left_width = left.columns.size();

        auto append_row = [&](size_t left_idx, size_t right_idx) {
            for (size_t out_idx = 0; out_idx < output_attrs.size(); ++out_idx) {
                auto [col_idx, _] = output_attrs[out_idx];
                if (col_idx < left_width) {
                    value_t val = left.columns[col_idx].value_at(left_idx);
                    if (out_idx < results.columns.size()) {
                        results.columns[out_idx].append(val);
                    }
                } else {
                    size_t right_col_idx = col_idx - left_width;
                    value_t val = right.columns[right_col_idx].value_at(right_idx);
                    if (out_idx < results.columns.size()) {
                        results.columns[out_idx].append(val);
                    }
                }
            }
            results.increment_rows();
        };

        for (size_t probe_idx = 0; probe_idx < probe_batch.row_count; ++probe_idx) {
            value_t key_val = probe_key_col.value_at(probe_idx);
            if (!key_val.is_int32()) {
                continue;
            }
            int32_t key = key_val.get_int32();
            auto     it = hash_table.find(key);
            if (it == hash_table.end()) {
                continue;
            }
            for (size_t build_idx : it->second) {
                size_t left_idx  = build_left ? build_idx : probe_idx;
                size_t right_idx = build_left ? probe_idx : build_idx;
                append_row(left_idx, right_idx);
            }
        }
    }
};

ColumnBatch execute_hash_join_columns(const Plan& plan, const JoinNode& join,
    const std::vector<std::tuple<size_t, DataType>>& output_attrs) {
    auto left_idx  = join.left;
    auto right_idx = join.right;

    auto left_batch  = execute_impl_columns(plan, left_idx);
    auto right_batch = execute_impl_columns(plan, right_idx);

    ColumnBatch result_batch(extract_types(output_attrs));
    JoinAlgorithmColumns join_algo{.build_left = join.build_left,
        .left = left_batch,
        .right = right_batch,
        .results = result_batch,
        .left_col = join.left_attr,
        .right_col = join.right_attr,
        .output_attrs = output_attrs};

    join_algo.run_int32();
    return result_batch;
}

ColumnBatch execute_scan_columns(const Plan& plan, const ScanNode& scan,
    const std::vector<std::tuple<size_t, DataType>>& output_attrs) {
    auto  table_id = scan.base_table_id;
    auto& input    = plan.inputs[table_id];
    return scan_to_column_batch(input, output_attrs, table_id);
}

ColumnBatch execute_impl_columns(const Plan& plan, size_t node_idx) {
    auto& node = plan.nodes[node_idx];
    return std::visit(
        [&](const auto& n) -> ColumnBatch {
            using T = std::decay_t<decltype(n)>;
            if constexpr (std::is_same_v<T, ScanNode>) {
                return execute_scan_columns(plan, n, node.output_attrs);
            } else if constexpr (std::is_same_v<T, JoinNode>) {
                return execute_hash_join_columns(plan, n, node.output_attrs);
            }
        },
        node.data);
}

ColumnarTable execute(const Plan& plan, [[maybe_unused]] void* context) {
    ColumnBatch result_columns = execute_impl_columns(plan, plan.root);

    namespace views = ranges::views;
    auto result_types = plan.nodes[plan.root].output_attrs
        | views::transform([](const auto& attr) { return std::get<1>(attr); })
        | ranges::to<std::vector<DataType>>();

    return build_columnar_from_batch(result_columns, result_types, plan.inputs);
}

} // new namespace Contest