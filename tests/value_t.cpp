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
TEST_CASE("ValueT → Columnar: NULL handling", "[valuet][null]") 
{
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

// -----------------------------------------------------------
// 5. MATERIALIZE_STRING ROUND-TRIP (SHORT VARCHAR)
// -----------------------------------------------------------
TEST_CASE("ValueT materialize_string round-trip", "[valuet][materialize]") 
{
    using namespace std::string_literals;

    std::vector<std::vector<Data>> rows{
        {"alpha"s},
        {"beta"s},
        {"gamma"s}
    };
    std::vector<DataType> types{DataType::VARCHAR};

    std::vector<ColumnarTable> inputs;
    inputs.emplace_back(Table(rows, types).to_columnar());
    const ColumnarTable& base = inputs[0];
    Table base_rows = Table::from_columnar(base);
    const auto& expected_rows = base_rows.table();
    REQUIRE(expected_rows.size() == rows.size());

    auto value_rows = copy_scan_vt(base, {{0, DataType::VARCHAR}}, 0);
    REQUIRE(value_rows.size() == rows.size());

    for (size_t idx = 0; idx < rows.size(); ++idx) {
        const value_t& cell = value_rows[idx][0];
        REQUIRE(cell.is_varchar());
        std::string restored = materialize_string(base, cell.get_string_ref());
        REQUIRE(restored == std::get<std::string>(expected_rows[idx][0]));
    }

    ColumnarTable rebuilt = build_columnar_from_value_t(value_rows, types, inputs);
    Table roundtrip = Table::from_columnar(rebuilt);
    REQUIRE(roundtrip.table() == expected_rows);
}

// -----------------------------------------------------------
// 6. MATERIALIZE_STRING WITH LONG VARCHAR PAGES
// -----------------------------------------------------------
TEST_CASE("ValueT materialize_string handles long VARCHAR pages", "[valuet][materialize][long]") 
{
    using namespace std::string_literals;

    std::string long_payload(PAGE_SIZE * 2 + 123, 'x');
    std::vector<std::vector<Data>> rows{
        {long_payload},
        {"tail"s}
    };
    std::vector<DataType> types{DataType::VARCHAR};

    std::vector<ColumnarTable> inputs;
    inputs.emplace_back(Table(rows, types).to_columnar());
    const ColumnarTable& base = inputs[0];
    Table base_rows = Table::from_columnar(base);
    const auto& expected_rows = base_rows.table();
    REQUIRE(expected_rows.size() == rows.size());

    REQUIRE(base.columns[0].pages.size() >= 2);

    auto value_rows = copy_scan_vt(base, {{0, DataType::VARCHAR}}, 0);
    REQUIRE(value_rows.size() == rows.size());

    for (size_t idx = 0; idx < rows.size(); ++idx) {
        const value_t& cell = value_rows[idx][0];
        REQUIRE(cell.is_varchar());
        std::string restored = materialize_string(base, cell.get_string_ref());
        REQUIRE(restored == std::get<std::string>(expected_rows[idx][0]));
    }

    ColumnarTable rebuilt = build_columnar_from_value_t(value_rows, types, inputs);
    Table roundtrip = Table::from_columnar(rebuilt);
    REQUIRE(roundtrip.table() == expected_rows);
}

// -----------------------------------------------------------
// 7. VALUE_T BIT-PACK INVARIANTS
// -----------------------------------------------------------
TEST_CASE("value_t encodes tags and payloads correctly", "[valuet][core][bitpack]") 
{
    value_t null_val = value_t::make_null();
    REQUIRE(null_val.is_null());
    REQUIRE(null_val.tag() == value_type::Null);
    REQUIRE(null_val.raw == 0);

    int32_t sample = -123456;
    value_t int_val = value_t::make_int32(sample);
    REQUIRE(int_val.is_int32());
    REQUIRE_FALSE(int_val.is_null());
    REQUIRE(int_val.get_int32() == sample);
    REQUIRE((int_val.raw & 0x3ull) == static_cast<uint64_t>(value_type::Int32));

    uint64_t packed = pack_string_ref(0x0AAAu, 0x55u, 0x12345u, 0x6789u);
    value_t str_val = value_t::make_varchar(packed);
    REQUIRE(str_val.is_varchar());
    REQUIRE(str_val.get_string_ref() == packed);
}

// -----------------------------------------------------------
// 8. PACK/UNPACK STRING REF BOUNDARIES
// -----------------------------------------------------------
TEST_CASE("pack_string_ref round-trips boundary values", "[valuet][core][pack]") 
{
    struct RefCase {
        uint16_t table_id;
        uint8_t column_id;
        uint32_t page_idx;
        uint16_t offset;
    };

    std::vector<RefCase> cases{
        {0, 0, 0, 0},
        {0x0FFFu, 0xFFu, 0x3FFFFu, 0xFFFFu},
        {123u, 45u, 67890u, 5432u}
    };

    for (const auto& c : cases) {
        uint64_t packed = pack_string_ref(c.table_id, c.column_id, c.page_idx, c.offset);
        uint16_t out_table;
        uint8_t out_col;
        uint32_t out_page;
        uint16_t out_offset;
        unpack_string_ref(packed, out_table, out_col, out_page, out_offset);
        REQUIRE(out_table == c.table_id);
        REQUIRE(out_col == c.column_id);
        REQUIRE(out_page == (c.page_idx & 0x3FFFFu));
        REQUIRE(out_offset == c.offset);
    }
}

// -----------------------------------------------------------
// 9. INT32 MULTI-PAGE COPY/BUILD ROUND-TRIP
// -----------------------------------------------------------
TEST_CASE("copy_scan_vt handles INT32 columns spanning multiple pages", "[valuet][scan][multipage]") 
{
    constexpr size_t row_count = 2300;
    std::vector<std::vector<Data>> rows;
    rows.reserve(row_count);
    for (size_t i = 0; i < row_count; ++i) {
        rows.push_back({static_cast<int32_t>(i)});
    }
    std::vector<DataType> types{DataType::INT32};

    Table t(rows, types);
    ColumnarTable base = t.to_columnar();
    std::vector<ColumnarTable> inputs;
    inputs.push_back(std::move(base));
    const ColumnarTable& base_ref = inputs[0];
    REQUIRE(base_ref.columns[0].pages.size() > 1);

    auto vt_rows = copy_scan_vt(base_ref, {{0, DataType::INT32}}, 0);
    REQUIRE(vt_rows.size() == row_count);

    ColumnarTable rebuilt = build_columnar_from_value_t(vt_rows, types, inputs);
    Table roundtrip = Table::from_columnar(rebuilt);
    REQUIRE(roundtrip.table() == rows);
}

// -----------------------------------------------------------
// 10. NULL HEAVY BUILDER ROUND-TRIP
// -----------------------------------------------------------
TEST_CASE("build_columnar_from_value_t preserves NULL patterns", "[valuet][null][builder]") 
{
    using namespace std::string_literals;
    std::monostate null;

    std::vector<std::vector<Data>> rows{
        {1, "x"s},
        {null, "y"s},
        {2, null},
        {null, null},
        {3, "z"s}
    };
    std::vector<DataType> types{DataType::INT32, DataType::VARCHAR};

    Table t(rows, types);
    ColumnarTable base = t.to_columnar();
    std::vector<ColumnarTable> inputs;
    inputs.push_back(std::move(base));
    const ColumnarTable& base_ref = inputs[0];

    auto vt_rows = copy_scan_vt(base_ref, {{0, DataType::INT32}, {1, DataType::VARCHAR}}, 0);
    REQUIRE(vt_rows.size() == rows.size());

    ColumnarTable rebuilt = build_columnar_from_value_t(vt_rows, types, inputs);
    Table roundtrip = Table::from_columnar(rebuilt);
    REQUIRE(roundtrip.table() == rows);
}

// -----------------------------------------------------------
// 11. ERROR PATH: UNKNOWN TABLE ID IN VARCHAR WRITER
// -----------------------------------------------------------
TEST_CASE("ValueTVarcharWriter rejects unknown table ids", "[valuet][error]") 
{
    std::vector<DataType> types{DataType::VARCHAR};
    std::vector<std::vector<Data>> rows{{std::string("seed")}};
    Table base(rows, types);
    ColumnarTable input = base.to_columnar();
    std::vector<ColumnarTable> inputs;
    inputs.push_back(std::move(input));

    uint64_t bad_ref = pack_string_ref(1u, 0u, 0u, 0u);
    std::vector<std::vector<value_t>> vt_rows(1, std::vector<value_t>(1, value_t::make_varchar(bad_ref)));

    REQUIRE_THROWS_AS(build_columnar_from_value_t(vt_rows, types, inputs), std::runtime_error);
}
