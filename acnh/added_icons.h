// The part of added_icons.cpp that needs no guest code
#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <nx/runtime.h>

#include "types/bcsv.h"
#include "util/zip.h"

namespace nx::added_icons {

struct Icon {
    uint32_t label;  // CRC32
    uint16_t index;
    const char* model;  // in the table's file
};

constexpr size_t kTextSize = 32;  // the game's for a model's name, terminator included

inline std::vector<Icon> index_added_rows(bcsv::Table& table, const char* table_name, const char* model_column) {
    std::vector<Icon> icons;
    if (table.ordered_count <= 0 || !table.resource || !table.resource->raw_data) return icons;
    const auto& file = *reinterpret_cast<const bcsv::Header*>(table.resource->raw_data);

    const int64_t label_at = file.offset_of(zip::crc32("Label string32"));
    const int64_t model_at = file.offset_of(zip::crc32(model_column));
    if (label_at < 0 || model_at < 0) {
        log("added icons: %s has no Label or %s column", table_name, model_column);
        return icons;
    }

    for (uint32_t k = 0; k < file.row_count && k < table.row_to_ordered.count; k++) {
        if (table.row_to_ordered.data[k] != bcsv::kNotOrdered || (k < table.row_enabled.count && !table.row_enabled.data[k])) continue;
        const uint8_t* row = file.row(k);
        const char* label = reinterpret_cast<const char*>(row + label_at);
        const char* model = reinterpret_cast<const char*>(row + model_at);
        const size_t label_size = strnlen(label, kTextSize), model_size = strnlen(model, kTextSize);
        const uint32_t hash = zip::crc32(std::string(label, label_size));

        const char* problem = nullptr;
        if (label_size == 0 || label_size == kTextSize) problem = "its label is empty or longer than 31 characters";
        else if (model_size == 0 || model_size == kTextSize) problem = "its ResName is empty or longer than 31 characters";
        else if (uint32_t(table.ordered_count) >= table.ordered_rows.count) problem = "the table lacks rows of the game's own";
        for (const Icon& other : icons)
            if (other.label == hash) problem = "its label is there twice";
        if (problem) {
            log("added icons: %s row %u (%.*s) left out: %s", table_name, k, int(label_size), label, problem);
            continue;
        }

        const auto index = uint16_t(table.ordered_count);
        table.ordered_rows.data[index] = row;
        table.row_to_ordered.data[k] = index;
        table.ordered_count++;
        icons.push_back({hash, index, model});
    }
    if (!icons.empty()) log("added icons: %zu in %s", icons.size(), table_name);
    return icons;
}

inline const Icon* find_item_icon(const std::vector<Icon>& icons, const uint8_t* item_row, uint32_t column) {
    if (icons.empty() || !item_row) return nullptr;
    const bcsv::Header* file = bcsv::header_of(item_row);
    const int64_t at = file ? file->offset_of(column) : -1;
    if (at < 0) return nullptr;
    uint32_t label;
    std::memcpy(&label, item_row + at, sizeof label);
    for (const Icon& icon : icons)
        if (icon.label == label) return &icon;
    return nullptr;
}

}  // namespace nx::added_icons
