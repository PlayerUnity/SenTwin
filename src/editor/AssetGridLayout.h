#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

// Dimensions are pixels, already DPI-scaled by the caller. No rendering dependencies.
struct AssetGridLayoutInput {
    double available_width = 0;
    std::size_t item_count = 0;
    double thumbnail_size = 64;
    double padding_x = 5, padding_y = 5;
    double column_spacing = 10, row_spacing = 10;
    double name_height = 28;
};
struct AssetGridItemPosition {
    std::size_t row;
    std::uint32_t column;
    double x, y, image_x, image_y, name_x, name_y;
};
struct AssetGridVisibleRange {
    std::size_t first_row = 0, end_row = 0;
    std::size_t first_item = 0, end_item = 0;
    double clamped_scroll = 0;
};
struct AssetGridLayout {
    std::uint32_t columns = 1;
    std::size_t rows = 0, item_count = 0;
    double cell_width = 0, cell_height = 0, total_content_height = 0;
    double thumbnail_size = 0, name_height = 0, padding_x = 0, padding_y = 0;
    double column_stride = 0, row_stride = 0;
    static AssetGridLayout calculate(AssetGridLayoutInput input) {
        const auto safe = [](double value, double fallback = 0) {
            // A finite UI ceiling also prevents overflow with hostile dimensions.
            return std::isfinite(value) ? std::clamp(value, 0.0, 1.0e9) : fallback;
        };
        AssetGridLayout result;
        result.item_count = input.item_count;
        result.thumbnail_size = std::max(1.0, safe(input.thumbnail_size, 64));
        result.name_height = safe(input.name_height, 28);
        result.padding_x = safe(input.padding_x); result.padding_y = safe(input.padding_y);
        result.cell_width = result.thumbnail_size + 2 * result.padding_x;
        result.cell_height = result.thumbnail_size + result.name_height + 2 * result.padding_y;
        const double gap = safe(input.column_spacing);
        result.column_stride = result.cell_width + gap;
        result.row_stride = result.cell_height + safe(input.row_spacing);
        const double count = std::floor((safe(input.available_width) + gap) / result.column_stride);
        result.columns = static_cast<std::uint32_t>(std::clamp(count, 1.0,
            static_cast<double>(std::numeric_limits<std::uint32_t>::max())));
        // Avoid overflow from item_count + columns - 1. Empty grids have zero height.
        result.rows = result.item_count / result.columns + (result.item_count % result.columns != 0);
        if (result.rows) result.total_content_height = result.cell_height +
            static_cast<double>(result.rows - 1) * result.row_stride;
        return result;
    }
    std::optional<AssetGridItemPosition> position(std::size_t index) const {
        if (index >= item_count) return {};
        const auto row = index / columns;
        const auto column = static_cast<std::uint32_t>(index % columns);
        const double x = column * column_stride, y = static_cast<double>(row) * row_stride;
        return AssetGridItemPosition{row, column, x, y, x + padding_x, y + padding_y,
            x + padding_x, y + padding_y + thumbnail_size};
    }
    AssetGridVisibleRange visible_range(double scroll, double viewport_height) const {
        AssetGridVisibleRange range;
        if (!rows || !columns || row_stride <= 0 || !std::isfinite(viewport_height) || viewport_height <= 0) return range;
        if (!std::isfinite(scroll)) scroll = 0;
        range.clamped_scroll = std::clamp(scroll, 0.0, std::max(0.0, total_content_height - viewport_height));
        const double first = std::floor(range.clamped_scroll / row_stride);
        range.first_row = first >= static_cast<double>(rows - 1) ? rows - 1 : static_cast<std::size_t>(first);
        const double end = std::ceil((range.clamped_scroll + viewport_height) / row_stride);
        range.end_row = end >= static_cast<double>(rows) ? rows : static_cast<std::size_t>(end);
        range.first_item = range.first_row * columns;
        range.end_item = range.end_row == rows ? item_count : range.end_row * columns;
        return range;
    }
};
