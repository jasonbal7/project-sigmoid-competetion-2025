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
#include <algorithm>
#include <atomic>
#include <thread>
#include <hash_unchained.h>
#include <hash_parallel.h>

namespace Contest {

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

        size_t expected = build_batch.row_count;

        size_t num_threads = std::thread::hardware_concurrency();
        if (num_threads == 0) num_threads = 1;
        
        // For small tables, reduce thread count to avoid overhead
        size_t total_rows = build_batch.row_count + probe_batch.row_count;
        if (total_rows < 8000) num_threads = 1;
        else if (total_rows < 50000) num_threads = std::min(num_threads, (size_t)4);

        ParallelHash<int32_t, size_t> hash_table(expected, num_threads);

        //PHASE 1 BUILD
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
            }
            else {
                for (size_t t = 0; t < num_threads; ++t) {
                    size_t start = t * build_rows_per_thread;
                    size_t end = std::min(start + build_rows_per_thread, build_batch.row_count);
                    if (start < end) threads.emplace_back(build_task, t, start, end);
                }
                for (auto& t : threads) t.join();
            }
        }

        //PHASE 2 FINALIZE
        hash_table.finalize();

        //PHASE 3 PROBE
        std::vector<ColumnBatch> local_results;
        local_results.resize(num_threads);

        auto result_types = column_batch_extract_types(output_attrs);
        for(size_t t=0; t<num_threads; ++t) local_results[t] = ColumnBatch(result_types);

        const column_t& probe_key_col = probe_batch.columns[probe_key_idx];
        size_t left_width = left.columns.size();

        // Precompute output column mapping to avoid recomputing per match
        struct ColMapping {
            bool from_left;
            size_t src_col_idx;
        };
        const size_t num_output_cols = output_attrs.size();
        std::vector<ColMapping> col_map(num_output_cols);
        for (size_t i = 0; i < num_output_cols; ++i) {
            auto [col_idx, dtype] = output_attrs[i];
            col_map[i].from_left = col_idx < left_width;
            col_map[i].src_col_idx = col_map[i].from_left ? col_idx : col_idx - left_width;
        }
        
        {
            std::vector<std::thread> threads;
            std::atomic_size_t next_probe_row{0};
            constexpr size_t kProbeChunk = 4096;

            auto probe_task = [&](size_t t) {
                auto& my_result_batch = local_results[t];

                auto append_match = [&](size_t left_idx, size_t right_idx) {
                    for (size_t out_idx = 0; out_idx < num_output_cols; ++out_idx) {
                        const auto& m = col_map[out_idx];
                        size_t src_row = m.from_left ? left_idx : right_idx;
                        const column_t& src = m.from_left ? left.columns[m.src_col_idx] : right.columns[m.src_col_idx];
                        my_result_batch.columns[out_idx].append(src.value_at(src_row));
                    }
                    my_result_batch.increment_rows();
                };

                while (true) {
                    //work stealing each thread claims the next chunk atomically.
                    size_t start = next_probe_row.fetch_add(kProbeChunk, std::memory_order_relaxed);
                    if (start >= probe_batch.row_count) {
                        break; //no more work to steal
                    }
                    size_t end = std::min(start + kProbeChunk, probe_batch.row_count);

                    for (size_t idx = start; idx < end; ++idx) {
                        value_t key_val = probe_key_col.value_at(idx);
                        if (!key_val.is_int32()) continue;

                        int32_t key = key_val.get_int32();

                        // find_entry integrates global bloom + per-slot bloom + directory lookup
                        auto [chain, len] = hash_table.find_entry(key);
                        if (!chain) continue;

                        for (size_t k = 0; k < len; ++k) {
                            if (chain[k].key == key) {
                                size_t build_idx = chain[k].val;
                                size_t l_idx = build_left ? build_idx : idx;
                                size_t r_idx = build_left ? idx : build_idx;
                                append_match(l_idx, r_idx);
                            }
                        }
                    }
                }
            };

            if (num_threads == 1) {
                probe_task(0);
            }
            else {
                for (size_t t = 0; t < num_threads; ++t) {
                    threads.emplace_back(probe_task, t);
                }
                for (auto& t : threads) t.join();
            }
        }

        //PHASE 4 MERGE RESULTS - bulk memcpy while keeping pages packed
        for (size_t t = 0; t < num_threads; ++t) {
            auto& local = local_results[t];
            if (local.row_count == 0) continue;
            for (size_t c = 0; c < results.columns.size(); ++c) {
                column_t& dst = results.columns[c];
                column_t& src = local.columns[c];
                for (auto& src_page : src.pages) {
                    size_t src_offset = 0;
                    while (src_offset < src_page.count) {
                        ColumnPage* dst_page = dst.ensure_back_page();
                        size_t space = ColumnPage::page_size - dst_page->count;
                        size_t to_copy = std::min(space, (size_t)(src_page.count - src_offset));
                        
                        std::memcpy(&dst_page->data[dst_page->count],
                                    &src_page.data[src_offset],
                                    to_copy * sizeof(value_t));
                        
                        for (size_t i = 0; i < to_copy; ++i) {
                            if (src_page.is_null(src_offset + i))
                                dst_page->set_null(dst_page->count + i);
                            else
                                dst_page->clear_null(dst_page->count + i);
                        }
                        
                        dst_page->count += to_copy;
                        dst.total_rows += to_copy;
                        src_offset += to_copy;
                    }
                }
            }
            results.row_count += local.row_count;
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
    
    // Build on smaller side - general optimization rule
    bool build_left = join.build_left;
    if (left_batch.row_count > 0 && right_batch.row_count > 0) {
        build_left = left_batch.row_count <= right_batch.row_count;
    }
    
    JoinAlgorithmColumns join_algo{.build_left = build_left,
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

    auto result_types = column_batch_extract_types(plan.nodes[plan.root].output_attrs);

    return build_columnar_from_batch(result_columns, result_types, plan.inputs);
}

void* build_context() {
    return nullptr;
}

void destroy_context([[maybe_unused]] void* context) {}

} // new namespace Contest