#include <hardware.h>
#include <plan.h>
#include <table.h>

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
        std::unordered_map<T, std::vector<size_t>> hash_table;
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

ColumnarTable execute(const Plan& plan, [[maybe_unused]] void* context) {
    namespace views = ranges::views;
    auto ret        = execute_impl(plan, plan.root);
    auto ret_types  = plan.nodes[plan.root].output_attrs
                   | views::transform([](const auto& v) { return std::get<1>(v); })
                   | ranges::to<std::vector<DataType>>();
    Table table{std::move(ret), std::move(ret_types)};
    return table.to_columnar();
}

void* build_context() {
    return nullptr;
}

void destroy_context([[maybe_unused]] void* context) {}

// old namespace Contest


//this is a test commit, understanding the code and the base solution, will start the implementaion soon

//my code 

template <typename Key, typename Value>

class RobinHoodHash {
    private: 
        struct Bucket {
            Key key;
            Value value;
            size_t psl; 
            bool occupied;

            Bucket(): psl(0), occupied(false) {}
        };

        std::vector <Bucket> table;  
        size_t num_elements;
        static constexpr double MAX_LOAD_FACTOR = 0.7;
        
        public: 
            RobinHoodHash(size_t initial_capacity = 16): table(initial_capacity), num_elements(0) {}

            Bucket* find(const Key& key);
            Bucket* end() { return nullptr; }
            void insert(const Key &key, const Value &value);
            size_t hash_func(const Key &key) const;  
            void rehash();
};

template <typename Key, typename Value>
size_t RobinHoodHash<Key, Value>::hash_func(const Key &key) const 
{
    return std::hash<Key>()(key) % table.size();
}

template <typename Key, typename Value>
void RobinHoodHash<Key, Value>::insert(const Key &key, const Value &value)
{
    size_t idx = hash_func(key);
    size_t psl = 0;
    Bucket new_bucket;
    new_bucket.key = key;
    new_bucket.value = value;
    new_bucket.psl = psl;
    new_bucket.occupied = true;

    while (true) {
        if (!table[idx].occupied) {         //not occupied put it in the bucket with index idx
            table[idx] = new_bucket;
            num_elements++;
            break;
        }
        else {                              
            if (table[idx].key == key) {            //key already exists append the value
                table[idx].value.insert(table[idx].value.end(), value.begin(), value.end());
                return;
            }

            if (table[idx].psl < new_bucket.psl) {      //check psl and "robin hood" swap
                std::swap(table[idx], new_bucket);
            }
        }

        idx = (idx + 1) % table.size();           //move to next bucket
        psl++;
        new_bucket.psl = psl;

        if (double(num_elements) / table.size() > MAX_LOAD_FACTOR) {
            rehash();
            insert(new_bucket.key, new_bucket.value);
            return;
        }
    }
}

template <typename Key, typename Value>
typename RobinHoodHash<Key, Value>::Bucket* RobinHoodHash<Key, Value>::find(const Key &key)
{
    size_t idx = hash_func(key);
    size_t current_psl = 0;

    while (true) {
        Bucket &bucket = table[idx];

        if (!bucket.occupied) {
            return nullptr;
        }

        if (bucket.key == key) {
            return &bucket;
        }

        if (bucket.psl < current_psl) {     //if current psl is greater than bucket psl key surely not found
            return nullptr;
        }

        idx = (idx + 1) % table.size();
        current_psl++;  
    }
}


template <typename Key, typename Value>
void RobinHoodHash<Key, Value>::rehash()
{
    std::vector <Bucket> old_table = std::move(table);
    table.assign(old_table.size() * 2, Bucket());
    num_elements = 0;

    for (auto &bucket: old_table) {
        if (bucket.occupied) {
            insert(bucket.key, bucket.value);
        }
    }
}

struct JoinRobinAlgorithm {
    bool                                             build_left;
    ExecuteResult&                                   left;
    ExecuteResult&                                   right;
    ExecuteResult&                                   results;
    size_t                                           left_col, right_col;
    const std::vector<std::tuple<size_t, DataType>>& output_attrs;

    template <class T>
    auto run_robin() {
        namespace views = ranges::views;

        // Use RobinHoodHash instead of unordered_map
        RobinHoodHash<T, std::vector<size_t>> hash_table;

        if (build_left) {
            // Build phase: iterate over left table
            for (auto&& [idx, record] : left | views::enumerate) {
                std::visit(
                    [&](const auto& key) {
                        using Tk = std::decay_t<decltype(key)>;
                        if constexpr (std::is_same_v<Tk, T>) {
                            auto* bucket = hash_table.find(key);
                            if (bucket == nullptr) {
                                hash_table.insert(key, std::vector<size_t>{idx});
                            } else {
                                bucket->value.push_back(idx);
                            }
                        } else if constexpr (!std::is_same_v<Tk, std::monostate>) {
                            throw std::runtime_error("wrong type of field");
                        }
                    },
                    record[left_col]
                );
            }

            //probe phase iterate over right table
            for (auto& right_record : right) {
                std::visit(
                    [&](const auto& key) {
                        using Tk = std::decay_t<decltype(key)>;
                        if constexpr (std::is_same_v<Tk, T>) {
                            auto* bucket = hash_table.find(key);
                            if (bucket != nullptr) {
                                for (auto left_idx : bucket->value) {
                                    auto& left_record = left[left_idx];
                                    std::vector<Data> new_record;
                                    new_record.reserve(output_attrs.size());
                                    for (auto [col_idx, _] : output_attrs) {
                                        if (col_idx < left_record.size()) {
                                            new_record.emplace_back(left_record[col_idx]);
                                        } else {
                                            new_record.emplace_back(
                                                right_record[col_idx - left_record.size()]
                                            );
                                        }
                                    }
                                    results.emplace_back(std::move(new_record));
                                }
                            }
                        } else if constexpr (!std::is_same_v<Tk, std::monostate>) {
                            throw std::runtime_error("wrong type of field");
                        }
                    },
                    right_record[right_col]
                );
            }
        } else {
            //build phase iterate over right table
            for (auto&& [idx, record] : right | views::enumerate) {
                std::visit(
                    [&](const auto& key) {
                        using Tk = std::decay_t<decltype(key)>;
                        if constexpr (std::is_same_v<Tk, T>) {
                            auto* bucket = hash_table.find(key);
                            if (bucket == nullptr) {
                                hash_table.insert(key, std::vector<size_t>{idx});
                            } else {
                                bucket->value.push_back(idx);
                            }
                        } else if constexpr (!std::is_same_v<Tk, std::monostate>) {
                            throw std::runtime_error("wrong type of field");
                        }
                    },
                    record[right_col]
                );
            }

            //probe phase iterate over left table
            for (auto& left_record : left) {
                std::visit(
                    [&](const auto& key) {
                        using Tk = std::decay_t<decltype(key)>;
                        if constexpr (std::is_same_v<Tk, T>) {
                            auto* bucket = hash_table.find(key);
                            if (bucket != nullptr) {
                                for (auto right_idx : bucket->value) {
                                    auto& right_record = right[right_idx];
                                    std::vector<Data> new_record;
                                    new_record.reserve(output_attrs.size());
                                    for (auto [col_idx, _] : output_attrs) {
                                        if (col_idx < left_record.size()) {
                                            new_record.emplace_back(left_record[col_idx]);
                                        } else {
                                            new_record.emplace_back(
                                                right_record[col_idx - left_record.size()]
                                            );
                                        }
                                    }
                                    results.emplace_back(std::move(new_record));
                                }
                            }
                        } else if constexpr (!std::is_same_v<Tk, std::monostate>) {
                            throw std::runtime_error("wrong type of field");
                        }
                    },
                    left_record[left_col]
                );
            }
        }
    }
};


ExecuteResult execute_hash_join_robin(const Plan&          plan,
                                const JoinNode&     join,
                                const std::vector<std::tuple<size_t, DataType>>& output_attrs) {
    auto left_idx    = join.left;
    auto right_idx   = join.right;
    auto& left_node  = plan.nodes[left_idx];
    auto& right_node = plan.nodes[right_idx];
    auto& left_types = left_node.output_attrs;
    auto& right_types = right_node.output_attrs;

    // Execute left and right subplans recursively
    auto left  = execute_impl(plan, left_idx);
    auto right = execute_impl(plan, right_idx);

    std::vector<std::vector<Data>> results;

    JoinRobinAlgorithm join_algorithm{
        .build_left   = join.build_left,
        .left         = left,
        .right        = right,
        .results      = results,
        .left_col     = join.left_attr,
        .right_col    = join.right_attr,
        .output_attrs = output_attrs
    };

    if (join.build_left) {
        switch (std::get<1>(left_types[join.left_attr])) {
            case DataType::INT32:   join_algorithm.run_robin<int32_t>(); break;
            case DataType::INT64:   join_algorithm.run_robin<int64_t>(); break;
            case DataType::FP64:    join_algorithm.run_robin<double>(); break;
            case DataType::VARCHAR: join_algorithm.run_robin<std::string>(); break;
        }
    } else {
        switch (std::get<1>(right_types[join.right_attr])) {
            case DataType::INT32:   join_algorithm.run_robin<int32_t>(); break;
            case DataType::INT64:   join_algorithm.run_robin<int64_t>(); break;
            case DataType::FP64:    join_algorithm.run_robin<double>(); break;
            case DataType::VARCHAR: join_algorithm.run_robin<std::string>(); break;
        }
    }

    return results;
}


ExecuteResult execute_impl_robin(const Plan& plan, size_t node_idx) {
    auto& node = plan.nodes[node_idx];
    return std::visit(
        [&](const auto& value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, JoinNode>) {
                return execute_hash_join_robin(plan, value, node.output_attrs);
            } else {
                return execute_scan(plan, value, node.output_attrs);
            }
        },
        node.data);
}


ColumnarTable execute_robin(const Plan& plan, [[maybe_unused]] void* context) {
    namespace views = ranges::views;
    auto ret        = execute_impl_robin(plan, plan.root);
    auto ret_types  = plan.nodes[plan.root].output_attrs
                   | views::transform([](const auto& v) { return std::get<1>(v); })
                   | ranges::to<std::vector<DataType>>();
    Table table{std::move(ret), std::move(ret_types)};
    return table.to_columnar();
}

} // new namespace Contest



// enum class HashAlgorithm {
//     BASE,
//     ROBIN,
//     HOPSCOTCH,
//     CUCKOO
// };


// return execute_selected_hash_join(plan, value, node.output_attrs);

// ExecuteResult execute_selected_hash_join(const Plan& plan,
//                                          const JoinNode& join,
//                                          const std::vector<std::tuple<size_t, DataType>>& output_attrs)
// {
//     switch (plan.hash_algo) { //store selection in Plan (explained below)
//         case HashAlgorithm::BASE:
//             return execute_hash_join(plan, join, output_attrs);
//         case HashAlgorithm::ROBIN:
//             return execute_hash_join_robin(plan, join, output_attrs);
//         case HashAlgorithm::HOPSCOTCH:
//             return execute_hash_join_hopscotch(plan, join, output_attrs);
//         case HashAlgorithm::CUCKOO:
//             return execute_hash_join_cuckoo(plan, join, output_attrs);
//     }
//     throw std::runtime_error("Unknown hash algorithm");
// }

//in plan.h
// struct Plan {
//     ...
//     HashAlgorithm hash_algo = HashAlgorithm::BASE; //BASE by default
// };

// plan.hash_algo = HashAlgorithm::ROBIN;

// execute()
//   ↳ execute_impl()
//       ↳ std::visit(...)
//           ↳ execute_selected_hash_join(...)
//                 ↳ one of: 
//                      • execute_hash_join (base)
//                      • execute_hash_join_robin
//                      • execute_hash_join_hopscotch
//                      • execute_hash_join_cuckoo