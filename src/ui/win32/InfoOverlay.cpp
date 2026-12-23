#include "InfoOverlay.h"

#include "CompatibleDeviceContext.h"
#include "Localization.h"
#include "SelectedGdiObject.h"
#include "WindowGeometry.h"
#include "resource.h"

#include <algorithm>
#include <cwctype>
#include <sstream>
#include <vector>

namespace
{
struct OverlayColors
{
    COLORREF background;
    COLORREF panel;
    COLORREF border;
    COLORREF text;
};

OverlayColors GetOverlayColors(bool light_theme)
{
    return light_theme ? OverlayColors{RGB(245, 245, 245), RGB(255, 255, 255), RGB(140, 140, 140), RGB(50, 50, 50)}
                       : OverlayColors{RGB(0, 0, 0), RGB(0, 0, 0), RGB(90, 90, 90), RGB(180, 180, 180)};
}

int CALLBACK CheckFontExistsProc(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM param)
{
    *reinterpret_cast<bool*>(param) = true;
    return 0;
}

const wchar_t* ResolveOverlayFontFace(HDC dc)
{
    static const wchar_t* cached_face = nullptr;
    if (cached_face != nullptr)
    {
        return cached_face;
    }

    bool has_segoe_ui = false;
    LOGFONTW query{};
    query.lfCharSet = DEFAULT_CHARSET;
    lstrcpyW(query.lfFaceName, L"Segoe UI");
    if (dc != nullptr)
    {
        EnumFontFamiliesExW(dc, &query, CheckFontExistsProc, reinterpret_cast<LPARAM>(&has_segoe_ui), 0);
    }
    cached_face = has_segoe_ui ? L"Segoe UI" : L"Tahoma";
    return cached_face;
}

INT MeasureTextWidth(HDC dc, const std::wstring& text)
{
    if (text.empty())
    {
        return 0;
    }
    SIZE size{};
    if (!GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size))
    {
        return 0;
    }
    return size.cx;
}

INT MeasureLineHeight(HDC dc)
{
    TEXTMETRICW metrics{};
    if (GetTextMetricsW(dc, &metrics) && metrics.tmHeight > 0)
    {
        return metrics.tmHeight;
    }
    SIZE size{};
    if (GetTextExtentPoint32W(dc, L"Ag", 2, &size) && size.cy > 0)
    {
        return size.cy;
    }
    return 16;
}

bool IsByteUnit(const std::wstring& token)
{
    return token == L"B" || token == L"KB" || token == L"MB" || token == L"GB" || token == L"TB" || token == L"o" ||
           token == L"Ko" || token == L"Mo" || token == L"Go" || token == L"To";
}

struct MetricCell
{
    std::wstring value;
    std::wstring suffix;
    bool is_byte_size{};
};

MetricCell SplitMetricCell(const std::wstring& text)
{
    std::size_t pos = 0;
    while (pos < text.size() &&
           (std::iswdigit(text[pos]) || text[pos] == L'.' || text[pos] == L',' || text[pos] == L'/' ||
            text[pos] == L'%'))
    {
        ++pos;
    }

    bool is_byte_size = false;
    if (pos > 0 && pos < text.size() && (text[pos] == L' ' || text[pos] == OverlayText::kNonbreakingSpace))
    {
        const std::size_t next_start = pos + 1;
        std::size_t next_end = next_start;
        while (next_end < text.size() && text[next_end] != L' ' && text[next_end] != OverlayText::kNonbreakingSpace)
        {
            ++next_end;
        }
        const auto next_token = text.substr(next_start, next_end - next_start);
        if (next_token == L"%" || IsByteUnit(next_token))
        {
            is_byte_size = IsByteUnit(next_token);
            pos = next_end;
        }
    }

    return MetricCell{text.substr(0, pos), text.substr(pos), is_byte_size};
}

enum class StructuredRowKind
{
    Grid,
    InlineGrid,
    Spacer,
    Plain
};

struct StructuredRow
{
    StructuredRowKind kind{StructuredRowKind::Plain};
    std::wstring label;
    std::vector<MetricCell> cells;
    std::vector<std::wstring> inline_parts;
    std::wstring plain;
};

struct StructuredLayout
{
    std::vector<StructuredRow> rows;
    INT label_width{};
    INT label_gap{};
    INT dot_width{};
    INT dot_gap{};
    INT line_height{};
    INT row_spacing{};
    INT spacer_height{};
    std::vector<INT> col_value_widths;
    std::vector<INT> col_suffix_widths;
    INT total_width{};
    INT total_height{};
};

std::vector<std::wstring> SplitLines(const std::wstring& text)
{
    std::vector<std::wstring> lines;
    std::size_t start = 0;
    while (start <= text.size())
    {
        const auto end = text.find(L'\n', start);
        auto line = end == std::wstring::npos ? text.substr(start) : text.substr(start, end - start);
        if (!line.empty() && line.back() == L'\r')
        {
            line.pop_back();
        }
        lines.push_back(std::move(line));
        if (end == std::wstring::npos)
        {
            break;
        }
        start = end + 1;
    }
    return lines;
}

std::vector<std::wstring> SplitTabs(const std::wstring& line)
{
    std::vector<std::wstring> fields;
    std::size_t start = 0;
    while (start <= line.size())
    {
        const auto end = line.find(L'\t', start);
        fields.push_back(end == std::wstring::npos ? line.substr(start) : line.substr(start, end - start));
        if (end == std::wstring::npos)
        {
            break;
        }
        start = end + 1;
    }
    return fields;
}

StructuredLayout ComputeStructuredLayout(HDC dc, const std::wstring& text, UINT dpi)
{
    StructuredLayout layout;
    layout.label_gap = WindowGeometry::ScaleForDpi(14, dpi);
    layout.dot_gap = WindowGeometry::ScaleForDpi(8, dpi);
    layout.row_spacing = WindowGeometry::ScaleForDpi(2, dpi);
    layout.spacer_height = WindowGeometry::ScaleForDpi(6, dpi);
    layout.line_height = MeasureLineHeight(dc);
    layout.dot_width = MeasureTextWidth(dc, L"\u00B7");

    const auto min_count_width = MeasureTextWidth(dc, L"88888");
    const auto min_byte_width = MeasureTextWidth(dc, L"888.8 MB");

    for (const auto& line : SplitLines(text))
    {
        if (line.empty())
        {
            layout.rows.push_back({StructuredRowKind::Spacer, {}, {}, {}, {}});
            continue;
        }
        if (line.find(L'\t') == std::wstring::npos)
        {
            StructuredRow row;
            row.kind = StructuredRowKind::Plain;
            row.plain = line;
            layout.rows.push_back(std::move(row));
            continue;
        }

        const auto fields = SplitTabs(line);
        StructuredRow row;
        row.label = fields[0];
        layout.label_width = (std::max)(layout.label_width, MeasureTextWidth(dc, row.label));

        const bool starts_with_number = fields.size() > 1 && !fields[1].empty() && std::iswdigit(fields[1][0]);
        if (!starts_with_number)
        {
            row.kind = StructuredRowKind::InlineGrid;
            for (std::size_t i = 1; i < fields.size(); ++i)
            {
                row.inline_parts.push_back(fields[i]);
            }
            layout.rows.push_back(std::move(row));
            continue;
        }

        row.kind = StructuredRowKind::Grid;
        for (std::size_t i = 1; i < fields.size(); ++i)
        {
            auto cell = SplitMetricCell(fields[i]);
            const auto col = i - 1;
            if (col >= layout.col_value_widths.size())
            {
                layout.col_value_widths.push_back(min_count_width);
                layout.col_suffix_widths.push_back(0);
            }
            const auto val_w = MeasureTextWidth(dc, cell.value);
            const auto min_w = cell.is_byte_size ? min_byte_width : min_count_width;
            layout.col_value_widths[col] = (std::max)(layout.col_value_widths[col], (std::max)(val_w, min_w));
            layout.col_suffix_widths[col] = (std::max)(layout.col_suffix_widths[col], MeasureTextWidth(dc, cell.suffix));
            row.cells.push_back(std::move(cell));
        }
        layout.rows.push_back(std::move(row));
    }

    const auto separator_advance = layout.dot_gap * 2 + layout.dot_width;
    for (std::size_t r = 0; r < layout.rows.size(); ++r)
    {
        const auto& row = layout.rows[r];
        INT row_width = 0;
        if (row.kind == StructuredRowKind::Spacer)
        {
            layout.total_height += layout.spacer_height;
            continue;
        }

        if (r > 0 && layout.rows[r - 1].kind != StructuredRowKind::Spacer)
        {
            layout.total_height += layout.row_spacing;
        }
        layout.total_height += layout.line_height;

        if (row.kind == StructuredRowKind::Plain)
        {
            row_width = MeasureTextWidth(dc, row.plain);
        }
        else if (row.kind == StructuredRowKind::InlineGrid)
        {
            row_width = layout.label_width + layout.label_gap;
            for (std::size_t i = 0; i < row.inline_parts.size(); ++i)
            {
                if (i > 0)
                {
                    row_width += separator_advance;
                }
                row_width += MeasureTextWidth(dc, row.inline_parts[i]);
            }
        }
        else if (row.kind == StructuredRowKind::Grid)
        {
            row_width = layout.label_width + layout.label_gap;
            for (std::size_t c = 0; c < row.cells.size(); ++c)
            {
                if (c > 0)
                {
                    row_width += separator_advance;
                }
                row_width += layout.col_value_widths[c] + layout.col_suffix_widths[c];
            }
        }
        layout.total_width = (std::max)(layout.total_width, row_width);
    }

    return layout;
}

void DrawStructuredLayout(HDC dc, const RECT& bounds, const StructuredLayout& layout)
{
    const auto separator_advance = layout.dot_gap * 2 + layout.dot_width;
    const INT bounds_left = static_cast<INT>(bounds.left);
    const INT bounds_right = static_cast<INT>(bounds.right);
    const INT bounds_bottom = static_cast<INT>(bounds.bottom);
    INT y = static_cast<INT>(bounds.top);

    for (std::size_t r = 0; r < layout.rows.size(); ++r)
    {
        const auto& row = layout.rows[r];
        if (row.kind == StructuredRowKind::Spacer)
        {
            y += layout.spacer_height;
            continue;
        }
        if (r > 0 && layout.rows[r - 1].kind != StructuredRowKind::Spacer)
        {
            y += layout.row_spacing;
        }

        const INT row_bottom = (std::min)(bounds_bottom, y + layout.line_height);
        if (y >= bounds_bottom)
        {
            break;
        }

        if (row.kind == StructuredRowKind::Plain)
        {
            RECT rect{bounds_left, y, bounds_right, row_bottom};
            DrawTextW(dc, row.plain.c_str(), -1, &rect, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            y += layout.line_height;
            continue;
        }

        RECT label_rect{bounds_left, y, (std::min)(bounds_right, bounds_left + layout.label_width), row_bottom};
        DrawTextW(dc, row.label.c_str(), -1, &label_rect, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
        INT x = bounds_left + layout.label_width + layout.label_gap;

        if (row.kind == StructuredRowKind::InlineGrid)
        {
            for (std::size_t i = 0; i < row.inline_parts.size() && x < bounds_right; ++i)
            {
                if (i > 0)
                {
                    RECT dot_rect{x + layout.dot_gap, y, (std::min)(bounds_right, x + layout.dot_gap + layout.dot_width),
                                  row_bottom};
                    DrawTextW(dc, L"\u00B7", -1, &dot_rect, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
                    x += separator_advance;
                }
                const auto part_w = MeasureTextWidth(dc, row.inline_parts[i]);
                RECT part_rect{x, y, (std::min)(bounds_right, x + part_w), row_bottom};
                DrawTextW(dc, row.inline_parts[i].c_str(), -1, &part_rect, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
                x += part_w;
            }
        }
        else if (row.kind == StructuredRowKind::Grid)
        {
            for (std::size_t c = 0; c < row.cells.size() && x < bounds_right; ++c)
            {
                if (c > 0)
                {
                    RECT dot_rect{x + layout.dot_gap, y, (std::min)(bounds_right, x + layout.dot_gap + layout.dot_width),
                                  row_bottom};
                    DrawTextW(dc, L"\u00B7", -1, &dot_rect, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
                    x += separator_advance;
                }
                const auto& cell = row.cells[c];
                const auto val_w = layout.col_value_widths[c];
                const auto suf_w = layout.col_suffix_widths[c];
                if (!cell.value.empty())
                {
                    RECT val_rect{x, y, (std::min)(bounds_right, x + val_w), row_bottom};
                    DrawTextW(dc, cell.value.c_str(), -1, &val_rect, DT_RIGHT | DT_SINGLELINE | DT_NOPREFIX);
                }
                if (!cell.suffix.empty())
                {
                    RECT suf_rect{x + val_w, y, (std::min)(bounds_right, x + val_w + suf_w), row_bottom};
                    DrawTextW(dc, cell.suffix.c_str(), -1, &suf_rect, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
                }
                x += val_w + suf_w;
            }
        }

        y += layout.line_height;
    }
}
} // namespace

std::wstring InfoOverlay::FailureText(ErrorCode error)
{
    switch (error)
    {
    case ErrorCode::InvalidArgument:
        return Localization::GetString(IDS_IMAGE_DATA);
    case ErrorCode::UnsupportedFormat:
        return Localization::GetString(IDS_IMAGE_UNSUPPORTED);
    case ErrorCode::IoFailure:
        return Localization::GetString(IDS_IMAGE_READ);
    default:
        return Localization::GetString(IDS_IMAGE_DECODE);
    }
}

std::wstring InfoOverlay::BuildStatsText(const InfoOverlayStatsSnapshot& snapshot)
{
    const auto language = Localization::GetLanguage();
    std::wstringstream text;
    std::size_t cached{};
    std::size_t loading{};
    std::size_t queued{};
    std::size_t errors{};
    std::size_t free_slots{};
    std::size_t maximum_slots{};
    ULONGLONG total_used_bytes{};
    for (const auto& target : snapshot.targets)
    {
        cached += target.ready;
        loading += target.loading;
        queued += target.loader_queued;
        errors += target.error;
        free_slots += target.free_slots;
        maximum_slots += target.maximum_slots;
        total_used_bytes += target.used_bytes;
    }

    text << Localization::GetString(IDS_STATS_ROW_FOLDER) << L"\t";
    if (snapshot.folder_position > 0 && snapshot.found_images > 0)
    {
        text << snapshot.folder_position << L" / " << snapshot.found_images;
    }
    else
    {
        text << snapshot.found_images << L" " << Localization::GetString(IDS_STATS_UNIT_FOUND);
    }

    if (snapshot.slideshow_running)
    {
        const auto mode_label = Localization::GetString(snapshot.random_slideshow ? IDS_STATS_MODE_RANDOM_SHORT
                                                                                  : IDS_STATS_MODE_SEQUENTIAL_SHORT);
        text << L"\r\n" << Localization::GetString(IDS_STATS_ROW_SLIDESHOW) << L"\t" << mode_label << L"\t"
             << snapshot.cycle_position << L" / " << snapshot.cycle_total;
        if (snapshot.cycle_total > 0)
        {
            text << L" (" << OverlayText::FormatPercent(snapshot.cycle_position, snapshot.cycle_total, language)
                 << L")";
        }
        if (snapshot.slideshow_interval_ms > 0)
        {
            text << L"\t" << OverlayText::FormatSeconds(snapshot.slideshow_interval_ms, language);
        }
    }

    text << L"\r\n" << Localization::GetString(IDS_STATS_ROW_CACHE) << L"\t" << cached << L" "
         << Localization::GetString(IDS_STATS_UNIT_CACHED) << L"\t"
         << OverlayText::FormatByteSize(total_used_bytes, language);
    if (snapshot.has_free_bytes)
    {
        text << L"\t" << OverlayText::FormatByteSize(snapshot.free_bytes, language) << L" "
             << Localization::GetString(IDS_STATS_UNIT_FREE);
    }

    text << L"\r\n" << Localization::GetString(IDS_STATS_ROW_LOADING) << L"\t" << loading << L" "
         << Localization::GetString(IDS_STATS_UNIT_LOADING) << L"\t" << queued << L" "
         << Localization::GetString(IDS_STATS_UNIT_QUEUED) << L"\t" << errors << L" "
         << Localization::GetString(IDS_STATS_UNIT_ERRORS) << L"\t" << free_slots << L"/" << maximum_slots << L" "
         << Localization::GetString(IDS_STATS_UNIT_SLOTS);

    if (snapshot.loaded)
    {
        const auto average = OverlayStatistics::AverageMilliseconds(snapshot.load_us, snapshot.loaded,
                                                                    language == UiLanguage::French);
        text << L"\t" << snapshot.loaded << L" " << Localization::GetString(IDS_STATS_UNIT_LOADED)
             << L"\t" << std::wstring(average.begin(), average.end()) << L" "
             << Localization::GetString(IDS_STATS_UNIT_AVERAGE);
    }

    for (const auto& target : snapshot.targets)
    {
        const auto total = OverlayStatistics::TargetTotal(snapshot.found_images, target.ready, target.loading,
                                                          target.queued, target.error);
        text << L"\r\n" << target.width << L" \u00D7 " << target.height << L"\t"
             << OverlayText::FormatPercent(target.ready, total, language) << L" "
             << Localization::GetString(IDS_STATS_UNIT_READY) << L"\t" << target.ready << L" "
             << Localization::GetString(IDS_STATS_UNIT_LOADED) << L"\t" << target.loading << L" "
             << Localization::GetString(IDS_STATS_UNIT_LOADING) << L"\t" << target.queued << L" "
             << Localization::GetString(IDS_STATS_UNIT_QUEUED) << L"\t" << target.error << L" "
             << Localization::GetString(IDS_STATS_UNIT_ERRORS) << L"\t"
             << OverlayText::FormatByteSize(target.used_bytes, language);
    }

    if (!snapshot.current_item_text.empty())
    {
        text << L"\r\n\r\n" << snapshot.current_item_text;
    }
    return text.str();
}

void InfoOverlay::ResetLayout()
{
    font_.reset();
    font_dpi_ = 0;
    Clear();
}

RECT InfoOverlay::CalculateRectangle(HDC dc, const std::wstring& text, UINT dpi, INT client_width, INT client_height)
{
    const auto inset = WindowGeometry::ScaleForDpi(16, dpi);
    const auto horizontal_padding = WindowGeometry::ScaleForDpi(8, dpi);
    const auto vertical_padding = WindowGeometry::ScaleForDpi(6, dpi);
    const auto fallback_width = WindowGeometry::ScaleForDpi(800, dpi);
    const auto fallback_height = WindowGeometry::ScaleForDpi(600, dpi);
    const auto available_width =
        (std::max)(1, (client_width > 0 ? client_width : fallback_width) - inset * 2 - horizontal_padding * 2);
    const auto available_height =
        (std::max)(1, (client_height > 0 ? client_height : fallback_height) - inset * 2 - vertical_padding * 2);
    const auto font = GetFont(dpi);
    SelectedGdiObject font_selection;
    if (font != nullptr)
    {
        font_selection = SelectedGdiObject(dc, font);
    }

    INT text_width = 0;
    INT text_height = 0;
    if (text.find(L'\t') != std::wstring::npos)
    {
        const auto layout = ComputeStructuredLayout(dc, text, dpi);
        text_width = (std::min)(available_width, layout.total_width);
        text_height = (std::min)(available_height, layout.total_height);
    }
    else
    {
        RECT text_rectangle{0, 0, available_width, available_height};
        DrawTextW(dc, text.c_str(), -1, &text_rectangle, DT_CALCRECT | DT_LEFT | DT_NOPREFIX);
        text_width = (std::min)(available_width, static_cast<INT>(text_rectangle.right - text_rectangle.left));
        text_height = (std::min)(available_height, static_cast<INT>(text_rectangle.bottom - text_rectangle.top));
    }

    return {inset, inset, inset + text_width + horizontal_padding * 2, inset + text_height + vertical_padding * 2};
}

void InfoOverlay::Draw(HDC dc, const RECT& rectangle, const std::wstring& text,
                       const ImgItem::DisplayState& display_state, UINT dpi, bool light_theme, UINT text_format,
                       COLORREF fallback_background, BOOL vertically_center_text)
{
    if (text.empty() || IsRectEmpty(&rectangle))
    {
        return;
    }

    const auto width = rectangle.right - rectangle.left;
    const auto height = rectangle.bottom - rectangle.top;
    CompatibleDeviceContext memory_dc(CreateCompatibleDC(dc));
    GdiObject<HBITMAP> bitmap(memory_dc.valid() ? CreateCompatibleBitmap(dc, width, height) : nullptr);
    if (!memory_dc.valid() || !bitmap.valid())
    {
        return;
    }

    SelectedGdiObject bitmap_selection(memory_dc.get(), bitmap.get());
    if (!bitmap_selection.valid())
    {
        return;
    }

    RECT background_rectangle{0, 0, width, height};
    const auto colors = GetOverlayColors(light_theme);
    GdiObject<HBRUSH> background_brush(CreateSolidBrush(fallback_background));
    if (background_brush.valid())
    {
        FillRect(memory_dc.get(), &background_rectangle, background_brush.get());
    }

    if (display_state.status == ImgItem::Status::Ready && display_state.frame != nullptr)
    {
        RECT image_rectangle{display_state.frame->offsetx(), display_state.frame->offsety(),
                             display_state.frame->offsetx() + display_state.frame->width(),
                             display_state.frame->offsety() + display_state.frame->height()};
        RECT intersection{};
        if (IntersectRect(&intersection, &rectangle, &image_rectangle))
        {
            const auto image_bitmap = display_state.frame->GetBitmap();
            CompatibleDeviceContext source_dc(CreateCompatibleDC(dc));
            if (source_dc.valid())
            {
                SelectedGdiObject source_bitmap_selection(source_dc.get(), image_bitmap.bitmap());
                if (source_bitmap_selection.valid())
                {
                    BitBlt(memory_dc.get(), intersection.left - rectangle.left, intersection.top - rectangle.top,
                           intersection.right - intersection.left, intersection.bottom - intersection.top,
                           source_dc.get(), intersection.left - image_rectangle.left,
                           intersection.top - image_rectangle.top, SRCCOPY);
                }
            }
        }
    }

    CompatibleDeviceContext panel_dc(CreateCompatibleDC(dc));
    GdiObject<HBITMAP> panel_bitmap(panel_dc.valid() ? CreateCompatibleBitmap(dc, width, height) : nullptr);
    if (panel_dc.valid() && panel_bitmap.valid())
    {
        SelectedGdiObject panel_bitmap_selection(panel_dc.get(), panel_bitmap.get());
        GdiObject<HBRUSH> panel_brush(CreateSolidBrush(colors.panel));
        if (panel_bitmap_selection.valid() && panel_brush.valid())
        {
            FillRect(panel_dc.get(), &background_rectangle, panel_brush.get());
        }

        if (panel_bitmap_selection.valid())
        {
            BLENDFUNCTION blend{};
            blend.BlendOp = AC_SRC_OVER;
            blend.SourceConstantAlpha = 128;
            AlphaBlend(memory_dc.get(), 0, 0, width, height, panel_dc.get(), 0, 0, width, height, blend);
        }
    }

    GdiObject<HPEN> border_pen(CreatePen(PS_SOLID, 1, colors.border));
    if (border_pen.valid())
    {
        SelectedGdiObject pen_selection(memory_dc.get(), border_pen.get());
        SelectedGdiObject brush_selection(memory_dc.get(), GetStockObject(NULL_BRUSH));
        Rectangle(memory_dc.get(), 0, 0, width, height);
    }

    SetBkMode(memory_dc.get(), TRANSPARENT);
    SetTextColor(memory_dc.get(), colors.text);
    const auto horizontal_padding = WindowGeometry::ScaleForDpi(8, dpi);
    const auto vertical_padding = WindowGeometry::ScaleForDpi(6, dpi);
    RECT text_rectangle{horizontal_padding, vertical_padding, width - horizontal_padding, height - vertical_padding};
    const auto font = GetFont(dpi);
    SelectedGdiObject font_selection;
    if (font != nullptr)
    {
        font_selection = SelectedGdiObject(memory_dc.get(), font);
    }

    if (text.find(L'\t') != std::wstring::npos && !vertically_center_text)
    {
        const auto layout = ComputeStructuredLayout(memory_dc.get(), text, dpi);
        DrawStructuredLayout(memory_dc.get(), text_rectangle, layout);
    }
    else if (!vertically_center_text)
    {
        // Shorten the directory portion first. Keep the dimensions and file size on their own line.
        const auto split = text.find(L"\r\n");
        const auto length = split == std::wstring::npos ? -1 : static_cast<int>(split);
        const auto line_height = DrawTextW(memory_dc.get(), text.c_str(), length, &text_rectangle,
                                           text_format | DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_END_ELLIPSIS);
        if (split != std::wstring::npos)
        {
            text_rectangle.top += line_height;
            DrawTextW(memory_dc.get(), text.c_str() + split + 2, -1, &text_rectangle,
                      text_format | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
    }
    else
    {
        RECT measured_text{0, 0, text_rectangle.right - text_rectangle.left, 0};
        DrawTextW(memory_dc.get(), text.c_str(), -1, &measured_text, text_format | DT_CALCRECT);
        const auto available_height = text_rectangle.bottom - text_rectangle.top;
        const auto text_height = measured_text.bottom - measured_text.top;
        if (text_height < available_height)
        {
            text_rectangle.top += (available_height - text_height) / 2;
            text_rectangle.bottom = text_rectangle.top + text_height;
        }
        DrawTextW(memory_dc.get(), text.c_str(), -1, &text_rectangle, text_format);
    }

    BitBlt(dc, rectangle.left, rectangle.top, width, height, memory_dc.get(), 0, 0, SRCCOPY);
}

HFONT InfoOverlay::GetFont(UINT dpi)
{
    dpi = dpi == 0 ? WindowGeometry::kDefaultDpi : dpi;
    if (font_.valid() && font_dpi_ == dpi)
    {
        return font_.get();
    }

    font_.reset();

    LOGFONTW log_font{};
    log_font.lfHeight = -MulDiv(10, static_cast<INT>(dpi), 72);
    log_font.lfWeight = FW_NORMAL;
    log_font.lfOutPrecision = OUT_TT_PRECIS;
    log_font.lfPitchAndFamily = DEFAULT_PITCH | FF_SWISS;
    BOOL font_smoothing{};
    UINT font_smoothing_type{};
    const auto clear_type_enabled = SystemParametersInfo(SPI_GETFONTSMOOTHING, 0, &font_smoothing, 0) &&
                                    font_smoothing &&
                                    SystemParametersInfo(SPI_GETFONTSMOOTHINGTYPE, 0, &font_smoothing_type, 0) &&
                                    font_smoothing_type == FE_FONTSMOOTHINGCLEARTYPE;
    log_font.lfQuality = clear_type_enabled ? CLEARTYPE_NATURAL_QUALITY : ANTIALIASED_QUALITY;
    HDC screen_dc = GetDC(nullptr);
    lstrcpyW(log_font.lfFaceName, ResolveOverlayFontFace(screen_dc));
    if (screen_dc != nullptr)
    {
        ReleaseDC(nullptr, screen_dc);
    }

    font_.reset(CreateFontIndirectW(&log_font));
    font_dpi_ = dpi;
    return font_.get();
}
