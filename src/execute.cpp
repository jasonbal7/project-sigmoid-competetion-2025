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

void* build_context() {
    return nullptr;
}

void destroy_context([[maybe_unused]] void* context) {}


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

        //read a value from value_t row at idx and extract int32_t key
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

        //Build phase
        for (size_t idx = 0; idx < build_side.size(); ++idx) {
            int32_t key;
            if (!extract_key(build_side[idx], build_key_idx, key)) {
                continue;
            }
            auto existing = hash_table.find(key);
            if (existing == hash_table.end()) {
                hash_table.emplace(key, std::vector<size_t>{idx});
            }
            else {
                existing->second.push_back(idx);
            }
        }

        //Probe phase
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
                    }
                    else {
                        new_row.push_back(right_row[col_idx - left_row.size()]);
                    }
                }
                results.push_back(std::move(new_row));
            }
        }
    }
};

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
ColumnarTable execute(const Plan& plan, [[maybe_unused]] void* context) 
{
    ExecuteResultVt result_vt = execute_impl_vt(plan, plan.root);

    namespace views = ranges::views;
    auto result_types = plan.nodes[plan.root].output_attrs
        | views::transform([](const auto& attr) { return std::get<1>(attr); })
        | ranges::to<std::vector<DataType>>();
        
    return build_columnar_from_value_t(result_vt, result_types, plan.inputs);
}


} // new namespace Contest