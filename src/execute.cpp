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
#include <thread>
#include <cstdlib>
#include <hash_unchained.h>
#include <hash_parallel.h>
#include <range/v3/range/conversion.hpp>
#include <range/v3/view/transform.hpp>
namespace Contest {

ColumnBatch execute_impl_columns(const Plan& plan, size_t node_idx);

// struct JoinAlgorithmColumns {
//     bool build_left;
//     ColumnBatch& left;
//     ColumnBatch& right;
//     ColumnBatch& results;
//     size_t left_col;
//     size_t right_col;
//     const std::vector<std::tuple<size_t, DataType>>& output_attrs;

//     void run_int32() {
//         const ColumnBatch& build_batch = build_left ? left : right;
//         const ColumnBatch& probe_batch = build_left ? right : left;
//         const size_t       build_key_idx = build_left ? left_col : right_col;
//         const size_t       probe_key_idx = build_left ? right_col : left_col;

//         size_t expected = build_batch.row_count ? build_batch.row_count : 1;
//         //size_t capacity = next_power_of_two(static_cast<size_t>(expected / 0.6));

//         // #if defined(HASH_CUCKOO)
//         //     CuckooHash<int32_t, std::vector<size_t>> hash_table(capacity);
//         // #elif defined(HASH_ROBIN)
//         //     RobinHoodHash<int32_t, std::vector<size_t>> hash_table(capacity);
//         // #elif defined(HASH_HOPSCOTCH)
//         //     HopscotchHash<int32_t, std::vector<size_t>> hash_table(capacity);
//         // #elif defined(HASH_STD)
//         //     std::unordered_map<int32_t, std::vector<size_t>> hash_table;
//         //     hash_table.reserve(build_batch.row_count * 2 + 1);
//         // #else
//         //     std::unordered_map<int32_t, std::vector<size_t>> hash_table;
//         //     hash_table.reserve(build_batch.row_count * 2 + 1);
//         // #endif

//         //HopscotchHash<int32_t, std::vector<size_t>> hash_table(capacity);
//         UnchainedHash<int32_t, std::vector<size_t>> hash_table(expected);


//         const column_t& build_key_col = build_batch.columns[build_key_idx];
//         const column_t& probe_key_col = probe_batch.columns[probe_key_idx];

//         for (size_t idx = 0; idx < build_batch.row_count; ++idx) {
//             value_t key_val = build_key_col.value_at(idx);
//             if (!key_val.is_int32()) {
//                 continue;
//             }
//             int32_t key = key_val.get_int32();
//             auto     existing = hash_table.find(key);
//             if (existing == hash_table.end()) {
//             hash_table.emplace(key, std::vector<size_t>{idx});
//             }
//             else {
//                 existing->second.push_back(idx);
//             }
//         }

//         hash_table.finalize();


        
//         size_t left_width = left.columns.size();

//         auto append_row = [&](size_t left_idx, size_t right_idx) {
//             for (size_t out_idx = 0; out_idx < output_attrs.size(); ++out_idx) {
//                 auto [col_idx, _] = output_attrs[out_idx];
//                 if (col_idx < left_width) {
//                     value_t val = left.columns[col_idx].value_at(left_idx);
//                     if (out_idx < results.columns.size()) {
//                         results.columns[out_idx].append(val);
//                     }
//                 }
//                 else {
//                     size_t right_col_idx = col_idx - left_width;
//                     value_t val = right.columns[right_col_idx].value_at(right_idx);
//                     if (out_idx < results.columns.size()) {
//                         results.columns[out_idx].append(val);
//                     }
//                 }
//             }
//             results.increment_rows();
//         };
        

//         for (size_t probe_idx = 0; probe_idx < probe_batch.row_count; ++probe_idx) {
//             value_t key_val = probe_key_col.value_at(probe_idx);
//             if (!key_val.is_int32()) {
//                 continue;
//             }
//             int32_t key = key_val.get_int32();
//             //printf("1\n");

//             auto     it = hash_table.find(key);
//             //printf("2\n");
//             if (it == hash_table.end()) {
//                 continue;
//             }
//             for (size_t build_idx : it->second) {
//                 size_t left_idx  = build_left ? build_idx : probe_idx;
//                 size_t right_idx = build_left ? probe_idx : build_idx;
//                 append_row(left_idx, right_idx);
//             }
//         }
       

//     }
// };
//Combined part B and C: execute using columnar batches directly with UnchainedHash
ColumnBatch execute_impl_columns(const Plan& plan, size_t node_idx);

struct JoinAlgorithmColumns {
    bool build_left;
    ColumnBatch& left;
    ColumnBatch& right;
    ColumnBatch& results;
    size_t left_col;
    size_t right_col;
    const std::vector<std::tuple<size_t, DataType>>& output_attrs;

  // ... (includes παραμένουν ίδια) ...

    void run_int32() {
        const ColumnBatch& build_batch = build_left ? left : right;
        const ColumnBatch& probe_batch = build_left ? right : left;
        const size_t       build_key_idx = build_left ? left_col : right_col;
        const size_t       probe_key_idx = build_left ? right_col : left_col;

        size_t expected = build_batch.row_count;

        size_t num_threads = std::thread::hardware_concurrency();
        if (num_threads == 0) num_threads = 1;

#ifdef SPC__THREAD_COUNT
        if (SPC__THREAD_COUNT > 0) {
            num_threads = std::min(num_threads, static_cast<size_t>(SPC__THREAD_COUNT));
        }
#endif


    ParallelHash<int32_t, size_t> hash_table(expected, num_threads);

        // --- PHASE 1: BUILD ---
        {
            std::vector<std::thread> threads;
            size_t safe_row_count = (build_batch.row_count > 0) ? build_batch.row_count : 1;
            size_t build_rows_per_thread = (safe_row_count + num_threads - 1) / num_threads;

            const column_t& build_key_col = build_batch.columns[build_key_idx];

            auto build_task = [&](size_t t, size_t start, size_t end) {
                for (size_t idx = start; idx < end; ++idx) {
                    value_t key_val = build_key_col.value_at(idx);
                    if (key_val.is_int32()) {
                        hash_table.consume(t, key_val.get_int32(), idx);
                    }
                }
            };

            if (num_threads == 1) {
                build_task(0, 0, build_batch.row_count);
            } else {
                for (size_t t = 0; t < num_threads; ++t) {
                    size_t start = t * build_rows_per_thread;
                    size_t end = std::min(start + build_rows_per_thread, build_batch.row_count);
                    if (start < end) threads.emplace_back(build_task, t, start, end);
                }
                for (auto& t : threads) t.join();
            }
        }

        // --- PHASE 2: FINALIZE ---
        hash_table.finalize();

        // --- PHASE 3: PROBE ---
        std::vector<ColumnBatch> local_results;
        local_results.resize(num_threads);

        auto result_types = column_batch_extract_types(output_attrs);
        for(size_t t=0; t<num_threads; ++t) local_results[t] = ColumnBatch(result_types);

        const column_t& probe_key_col = probe_batch.columns[probe_key_idx];
        size_t left_width = left.columns.size();
        
        {
            std::vector<std::thread> threads;
            size_t safe_probe_count = (probe_batch.row_count > 0) ? probe_batch.row_count : 1;
            size_t probe_rows_per_thread = (safe_probe_count + num_threads - 1) / num_threads;

            auto probe_task = [&](size_t t, size_t start, size_t end) {
                auto& my_result_batch = local_results[t];
                
                auto append_match = [&](size_t left_idx, size_t right_idx) {
                    for (size_t out_idx = 0; out_idx < output_attrs.size(); ++out_idx) {
                        auto [col_idx, _] = output_attrs[out_idx];
                        value_t val = value_t::make_null();
                        if (col_idx < left_width) val = left.columns[col_idx].value_at(left_idx);
                        else val = right.columns[col_idx - left_width].value_at(right_idx);
                        my_result_batch.columns[out_idx].append(val);
                    }
                    my_result_batch.increment_rows();
                };

                for (size_t idx = start; idx < end; ++idx) {
                    value_t key_val = probe_key_col.value_at(idx);
                    if (!key_val.is_int32()) continue;

                    int32_t key = key_val.get_int32();
                    
                    // ΑΛΛΑΓΗ ΕΔΩ: Περνάμε το KEY, όχι το hash
                    auto* chain = hash_table.find_chain_start(key);
                    if (!chain) continue;

                    size_t len = hash_table.get_bucket_size(key);
                    for(size_t k = 0; k < len; ++k) {
                        if (chain[k].key == key) {
                            size_t build_idx = chain[k].val;
                            size_t l_idx = build_left ? build_idx : idx;
                            size_t r_idx = build_left ? idx : build_idx;
                            append_match(l_idx, r_idx);
                        }
                    }
                }
            };

            if (num_threads == 1) {
                probe_task(0, 0, probe_batch.row_count);
            } else {
                for (size_t t = 0; t < num_threads; ++t) {
                    size_t start = t * probe_rows_per_thread;
                    size_t end = std::min(start + probe_rows_per_thread, probe_batch.row_count);
                    if (start < end) threads.emplace_back(probe_task, t, start, end);
                }
                for (auto& t : threads) t.join();
            }
        }

        // --- PHASE 4: MERGE ---
        for (size_t t = 0; t < num_threads; ++t) {
            ColumnBatch& local = local_results[t];
            if (local.row_count == 0) continue;
            for (size_t r = 0; r < local.row_count; ++r) {
                for (size_t c = 0; c < results.columns.size(); ++c) {
                    results.columns[c].append(local.columns[c].value_at(r));
                }
                results.increment_rows();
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

    ColumnBatch result_batch(column_batch_extract_types(output_attrs));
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

void* build_context() {
    return nullptr;
}

void destroy_context([[maybe_unused]] void* context) {}

} // new namespace Contest