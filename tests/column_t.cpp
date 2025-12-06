#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <variant>

#include <column_t.h>
#include <plan.h>
#include <table.h>

using namespace Contest;

namespace {

static ColumnarTable make_columnar
(const std::vector<std::vector<Data>>& rows,const std::vector<DataType>& types) 
{
    return Table(rows, types).to_columnar();
}

static Table to_table(const ColumnarTable& ct) 
{
    return Table::from_columnar(ct);
}

} // namespace

TEST_CASE("column_t: INT32 scan to batch", "[column_t][scan][int32]") 
{
    std::vector<std::vector<Data>> rows{{1}, {2}, {std::monostate{}}, {4}};
    std::vector<DataType> types{DataType::INT32};

    ColumnarTable input = make_columnar(rows, types);
    std::vector<std::tuple<size_t, DataType>> attrs{{0, DataType::INT32}};

    ColumnBatch batch = scan_to_column_batch(input, attrs, /*table_id=*/0);

    REQUIRE(batch.num_columns() == 1);
    REQUIRE(batch.num_rows() == input.num_rows);

    REQUIRE(batch.columns[0].total_rows == input.num_rows);
    REQUIRE(batch.columns[0].value_at(0).get_int32() == 1);
    REQUIRE(batch.columns[0].value_at(1).get_int32() == 2);
    REQUIRE(batch.columns[0].value_at(2).is_null());
    REQUIRE(batch.columns[0].value_at(3).get_int32() == 4);
}

TEST_CASE("column_t: VARCHAR scan keeps refs", "[column_t][scan][varchar]") 
{
    using namespace std::string_literals;
    std::vector<std::vector<Data>> rows{{"alpha"s}, {std::monostate{}}, {"beta"s}};
    std::vector<DataType> types{DataType::VARCHAR};

    ColumnarTable input = make_columnar(rows, types);
    std::vector<std::tuple<size_t, DataType>> attrs{{0, DataType::VARCHAR}};

    ColumnBatch batch = scan_to_column_batch(input, attrs, /*table_id=*/0);

    REQUIRE(batch.num_columns() == 1);
    REQUIRE(batch.num_rows() == input.num_rows);

    auto v0 = batch.columns[0].value_at(0);
    auto v1 = batch.columns[0].value_at(1);
    auto v2 = batch.columns[0].value_at(2);

    REQUIRE(v0.is_varchar());
    REQUIRE(v1.is_null());
    REQUIRE(v2.is_varchar());

    // round-trip through builder to verify the references remain valid
    std::vector<ColumnarTable> inputs;
    inputs.emplace_back(std::move(input));
    ColumnarTable rebuilt = build_columnar_from_batch(batch, {DataType::VARCHAR}, inputs);

    Table out = to_table(rebuilt);
    REQUIRE(out.table().size() == 3);
    REQUIRE(std::get<std::string>(out.table()[0][0]) == "alpha");
    REQUIRE(std::holds_alternative<std::monostate>(out.table()[1][0]));
    REQUIRE(std::get<std::string>(out.table()[2][0]) == "beta");
}

TEST_CASE("column_t: build_columnar_from_batch round trip", "[column_t][build]") 
{
    using namespace std::string_literals;

    std::vector<std::vector<Data>> rows{{1, "one"s}, {2, "two"s}, {3, std::monostate{}}};
    std::vector<DataType> types{DataType::INT32, DataType::VARCHAR};

    ColumnarTable input = make_columnar(rows, types);
    std::vector<std::tuple<size_t, DataType>> attrs{{0, DataType::INT32}, {1, DataType::VARCHAR}};

    ColumnBatch batch = scan_to_column_batch(input, attrs, /*table_id=*/0);

    std::vector<ColumnarTable> inputs;
    inputs.emplace_back(std::move(input));
    ColumnarTable rebuilt = build_columnar_from_batch(batch, {DataType::INT32, DataType::VARCHAR}, inputs);

    Table out = to_table(rebuilt);
    REQUIRE(out.table().size() == rows.size());

    auto expected = rows;
    std::sort(out.table().begin(), out.table().end());
    std::sort(expected.begin(), expected.end());
    REQUIRE(out.table() == expected);
}
