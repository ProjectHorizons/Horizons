// The game's tables (Bcsv/*.bcsv)
#pragma once

#include <cstddef>
#include <cstdint>

#include "sead.h"

namespace bcsv {

struct Column {
    uint32_t name;  // CRC32 of "<name> <type>"
    uint32_t offset;
};

// Followed by the columns, then the rows
struct Header {
    uint32_t row_count;
    uint32_t row_size;
    uint16_t column_count;
    bool extended;  // 16 more bytes before the columns
    uint8_t lang;

    const Column* columns() const { return reinterpret_cast<const Column*>(this + 1) + (extended ? 2 : 0); }
    const uint8_t* row(uint32_t index) const {
        return reinterpret_cast<const uint8_t*>(columns() + column_count) + size_t(index) * row_size;
    }

    int64_t offset_of(uint32_t name) const {
        for (int k = 0; k < column_count; k++)
            if (columns()[k].name == name) return columns()[k].offset;
        return -1;
    }
};
static_assert(sizeof(Header) == 0xc);

// A row starts with its own offset in the file; the game takes 0 as none
inline const Header* header_of(const uint8_t* row) {
    const uint32_t offset = *reinterpret_cast<const uint32_t*>(row);
    return offset ? reinterpret_cast<const Header*>(row - offset) : nullptr;
}

constexpr uint16_t kNotOrdered = 0xffff;  // in row_to_ordered

struct Table {
    uint8_t _unk_0[0xb0];
    sead::DirectResource* resource;
    uint8_t _unk_b8[0x10];
    sead::Buffer<uint8_t> row_enabled;
    uint8_t _unk_d8[0xd8];
    sead::Buffer<const uint8_t*> ordered_rows;
    int32_t ordered_count;
    uint8_t _unk_1c4[4];
    sead::Buffer<uint16_t> row_to_ordered;
};
static_assert(offsetof(Table, resource) == 0xb0);
static_assert(offsetof(Table, row_enabled) == 0xc8);
static_assert(offsetof(Table, ordered_rows) == 0x1b0);
static_assert(offsetof(Table, ordered_count) == 0x1c0);
static_assert(offsetof(Table, row_to_ordered) == 0x1c8);
static_assert(sizeof(Table) == 0x1d8);

// One whose rows are also found by a number of their own (an item's id): null where no row has it
struct KeyedTable : Table {
    sead::Buffer<const uint8_t*> rows_by_key;  // from min_key on
    uint8_t _unk_1e8[0x10];
    uint16_t min_key;
};
static_assert(sizeof(KeyedTable) == 0x200);

}  // namespace bcsv
