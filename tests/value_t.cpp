#include <catch2/catch_test_macros.hpp>

#include <plan.h>
#include <table.h>
#include <value_t.h>

using namespace Contest;

static Table table_from_columnar(const ColumnarTable& ct) 
{
    return Table::from_columnar(ct);
}

// -----------------------------------------------------------
// 1. INT32-ONLY SCAN TEST
// -----------------------------------------------------------
TEST_CASE("ValueT → Columnar: INT32-only scan", "[valuet][scan]") 
{
    Plan plan;

    // Create scan node for table 0
    plan.new_scan_node(0, {{0, DataType::INT32}});

    // Build a simple table {1,2,3}
    std::vector<std::vector<Data>> rows{
        {1}, {2}, {3}
    };
    std::vector<DataType> types{DataType::INT32};

    Table t(std::move(rows), std::move(types));
    plan.inputs.emplace_back(t.to_columnar());
    plan.root = 0;

    void* ctx = build_context();
    ColumnarTable result = execute(plan, ctx);
    destroy_context(ctx);

    REQUIRE(result.num_rows == 3);
    REQUIRE(result.columns.size() == 1);
    REQUIRE(result.columns[0].type == DataType::INT32);

    Table out = table_from_columnar(result);
    std::vector<std::vector<Data>> expected{
        {1}, {2}, {3}
    };
    REQUIRE(out.table() == expected);
}

// -----------------------------------------------------------
// 2. VARCHAR-ONLY SCAN TEST
// -----------------------------------------------------------
TEST_CASE("ValueT → Columnar: VARCHAR-only scan", "[valuet][scan][varchar]") 
{
    Plan plan;

    plan.new_scan_node(0, {{0, DataType::VARCHAR}});

    using namespace std::string_literals;

    std::vector<std::vector<Data>> rows{
        {"apple"s},
        {"banana"s},
        {"cherry"s}
    };
    std::vector<DataType> types{DataType::VARCHAR};

    Table t(std::move(rows), std::move(types));
    plan.inputs.emplace_back(t.to_columnar());
    plan.root = 0;

    void* ctx = build_context();
    ColumnarTable result = execute(plan, ctx);
    destroy_context(ctx);

    REQUIRE(result.num_rows == 3);
    REQUIRE(result.columns.size() == 1);
    REQUIRE(result.columns[0].type == DataType::VARCHAR);

    Table out = table_from_columnar(result);

    std::vector<std::vector<Data>> expected{
        {"apple"s},
        {"banana"s},
        {"cherry"s}
    };
    REQUIRE(out.table() == expected);
}

// -----------------------------------------------------------
// 3. MIXED JOIN TEST (INT32 JOIN ON KEY, RETURNING (INT32, VARCHAR))
// -----------------------------------------------------------
TEST_CASE("ValueT → Columnar: join with mixed columns", "[valuet][join]") 
{
    Plan plan;

    plan.new_scan_node(0, {{0, DataType::INT32}, {1, DataType::VARCHAR}});
    plan.new_scan_node(1, {{0, DataType::INT32}, {1, DataType::VARCHAR}});
    plan.new_join_node(
        true,              // build on left
        0, 1,
        0, 0,              // join INT32 on col0 = col0
        {{0, DataType::INT32}, {1, DataType::VARCHAR}} // output INT32 + left VARCHAR
    );

    using namespace std::string_literals;

    std::vector<std::vector<Data>> rows1{
        {1, "a"s},
        {2, "b"s},
        {3, "c"s}
    };
    std::vector<std::vector<Data>> rows2{
        {1, "x"s},
        {3, "y"s},
    };
    std::vector<DataType> types{DataType::INT32, DataType::VARCHAR};

    plan.inputs.emplace_back(Table(rows1, types).to_columnar());
    plan.inputs.emplace_back(Table(rows2, types).to_columnar());
    plan.root = 2;

    void* ctx = build_context();
    ColumnarTable result = execute(plan, ctx);
    destroy_context(ctx);

    REQUIRE(result.num_rows == 2);
    REQUIRE(result.columns.size() == 2);
    REQUIRE(result.columns[0].type == DataType::INT32);
    REQUIRE(result.columns[1].type == DataType::VARCHAR);

    Table out = table_from_columnar(result);

    std::vector<std::vector<Data>> expected{
        {1, "a"s},
        {3, "c"s},
    };

    std::sort(out.table().begin(), out.table().end());
    std::sort(expected.begin(), expected.end());

    REQUIRE(out.table() == expected);
}

// -----------------------------------------------------------
// 4. NULL HANDLING TEST
// -----------------------------------------------------------
TEST_CASE("ValueT → Columnar: NULL handling", "[valuet][null]") {
    Plan plan;

    plan.new_scan_node(0, {{0, DataType::INT32}, {1, DataType::VARCHAR}});

    using namespace std::string_literals;
    std::monostate null;

    std::vector<std::vector<Data>> rows{
        {1, "a"s},
        {null, "b"s},
        {3, null},
        {null, null}
    };
    std::vector<DataType> types{DataType::INT32, DataType::VARCHAR};

    plan.inputs.emplace_back(Table(rows, types).to_columnar());
    plan.root = 0;

    void* ctx = build_context();
    ColumnarTable result = execute(plan, ctx);
    destroy_context(ctx);

    REQUIRE(result.num_rows == 4);
    REQUIRE(result.columns.size() == 2);

    REQUIRE(result.columns[0].type == DataType::INT32);
    REQUIRE(result.columns[1].type == DataType::VARCHAR);

    Table out = table_from_columnar(result);

    REQUIRE(out.table().size() == 4);
    REQUIRE(out.table()[0][0].index() != std::variant_npos); // sanity check
}
