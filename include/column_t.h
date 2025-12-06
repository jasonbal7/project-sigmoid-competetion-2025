#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "plan.h"
#include "value_t.h"

struct ColumnPage {
    static constexpr size_t page_size = 1024;
    value_t data[page_size];
    uint8_t null_bitmap[(page_size + 7) / 8]{};
    uint16_t count{0};

    void set_null(size_t idx) {
        null_bitmap[idx / 8] |= (1u << (idx % 8));
    }

    void clear_null(size_t idx) {
        null_bitmap[idx / 8] &= ~(1u << (idx % 8));
    }

    bool is_null(size_t idx) const {
        return null_bitmap[idx / 8] & (1u << (idx % 8));
    }

    bool full() const { return count >=  page_size; }
};

struct column_t {
    DataType type;
    std::vector<ColumnPage> pages;
    size_t total_rows{0};

    explicit column_t(DataType type): type(type) {}

    ColumnPage* ensure_back_page() {
        if (pages.empty() || pages.back().full()) {
            pages.emplace_back();
        }
        return &pages.back();
    }

    void append(value_t val) {
        ColumnPage* page = ensure_back_page();
        size_t idx = page->count;
        if (val.is_null()) {
            page->set_null(idx);
            page->data[idx] = value_t::make_null();
        } else {
            page->clear_null(idx);
            page->data[idx] = val;
        }
        ++page->count;
        ++total_rows;
    }

    void append_int32(int32_t v) { append(value_t::make_int32(v)); }

    void append_varchar(uint64_t packed_ref) { append(value_t::make_varchar(packed_ref)); }
};
