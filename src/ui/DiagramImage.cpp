#include "ui/DiagramImage.h"

#include <wx/graphics.h>
#include <wx/wx.h>

#include <cmath>
#include <memory>

namespace {

wxString Utf8(const std::string &text)
{
    return wxString::FromUTF8(text);
}

wxFont DiagramFont(bool bold)
{
    wxFontInfo info(wxSize(0, 13));
    info.FaceName("Segoe UI");
    if (bold)
        info.Bold();
    return wxFont(info);
}

struct Colours {
    wxColour fill;
    wxColour border;
    wxColour text;
};

Colours ColoursOf(core::DrawnBox::Style style)
{
    using Style = core::DrawnBox::Style;
    switch (style) {
    case Style::Table:
        return {wxColour(0xFF, 0xFF, 0xFF), wxColour(0x1F, 0x4E, 0x79), wxColour(0x11, 0x18, 0x27)};
    case Style::Client:
        return {wxColour(0xE0, 0xF2, 0xFE), wxColour(0x02, 0x84, 0xC7), wxColour(0x0C, 0x4A, 0x6E)};
    case Style::Frontend:
        return {wxColour(0xFE, 0xF3, 0xC7), wxColour(0xD9, 0x77, 0x06), wxColour(0x78, 0x35, 0x0F)};
    case Style::Database:
    case Style::Cache:
    case Style::Storage:
        return {wxColour(0xDC, 0xFC, 0xE7), wxColour(0x16, 0xA3, 0x4A), wxColour(0x14, 0x53, 0x2D)};
    case Style::Queue:
        return {wxColour(0xF3, 0xE8, 0xFF), wxColour(0x93, 0x33, 0xEA), wxColour(0x58, 0x1C, 0x87)};
    case Style::External:
        return {wxColour(0xF3, 0xF4, 0xF6), wxColour(0x6B, 0x72, 0x80), wxColour(0x37, 0x41, 0x51)};
    case Style::Service:
        break;
    }
    return {wxColour(0xDB, 0xEA, 0xFE), wxColour(0x25, 0x63, 0xEB), wxColour(0x1E, 0x3A, 0x8A)};
}

void DrawText(wxGraphicsContext &gc, const std::string &text, bool bold, const wxColour &colour, double centreX,
              double top)
{
    gc.SetFont(DiagramFont(bold), colour);
    double width = 0, height = 0;
    gc.GetTextExtent(Utf8(text), &width, &height);
    gc.DrawText(Utf8(text), centreX - width / 2, top);
}

void DrawBox(wxGraphicsContext &gc, const core::DrawnBox &box)
{
    using Style = core::DrawnBox::Style;
    const Colours colours = ColoursOf(box.style);
    const double lineHeight = box.lineHeight;
    if (box.style == Style::Table) {
        gc.SetPen(wxPen(colours.border, 1));
        gc.SetBrush(wxBrush(colours.fill));
        gc.DrawRoundedRectangle(box.x, box.y, box.width, box.height, 4);
        // The header, with the table's name in white.
        wxGraphicsPath header = gc.CreatePath();
        header.AddRoundedRectangle(box.x, box.y, box.width, lineHeight + 2, 4);
        header.AddRectangle(box.x, box.y + lineHeight - 2, box.width, 4);
        gc.SetPen(*wxTRANSPARENT_PEN);
        gc.SetBrush(wxBrush(colours.border));
        gc.FillPath(header, wxWINDING_RULE);
        DrawText(gc, box.title, true, *wxWHITE, box.x + box.width / 2, box.y + 4);
        gc.SetFont(DiagramFont(false), colours.text);
        for (std::size_t i = 0; i < box.lines.size(); ++i) {
            const double top = box.y + lineHeight * static_cast<double>(i + 1) + 2;
            if (i % 2 == 1) {
                gc.SetBrush(wxBrush(wxColour(0xF3, 0xF6, 0xFA)));
                gc.DrawRectangle(box.x + 1, top - 1, box.width - 2, lineHeight);
            }
            gc.DrawText(Utf8(box.lines[i]), box.x + 12, top + 3);
        }
        return;
    }

    wxPen pen(colours.border, 1.5);
    if (box.style == Style::External)
        pen.SetStyle(wxPENSTYLE_SHORT_DASH);
    gc.SetPen(pen);
    gc.SetBrush(wxBrush(colours.fill));
    if (box.style == Style::Database || box.style == Style::Cache || box.style == Style::Storage) {
        // A cylinder.
        const double rim = 8;
        const double bottom = box.y + box.height - rim;
        const double bulge = rim * 4 / 3; // a Bezier curve this deep makes half an ellipse
        wxGraphicsPath body = gc.CreatePath();
        body.MoveToPoint(box.x, box.y + rim);
        body.AddLineToPoint(box.x, bottom);
        body.AddCurveToPoint(box.x, bottom + bulge, box.x + box.width, bottom + bulge, box.x + box.width, bottom);
        body.AddLineToPoint(box.x + box.width, box.y + rim);
        gc.DrawPath(body);
        gc.DrawEllipse(box.x, box.y, box.width, 2 * rim);
    } else if (box.style == Style::Client) {
        gc.DrawRoundedRectangle(box.x, box.y, box.width, box.height, box.height / 2);
    } else {
        gc.DrawRoundedRectangle(box.x, box.y, box.width, box.height, 6);
    }
    const double textTop = box.y + (box.height - lineHeight * static_cast<double>(1 + box.lines.size())) / 2 + 4;
    DrawText(gc, box.title, true, colours.text, box.x + box.width / 2, textTop);
    for (std::size_t i = 0; i < box.lines.size(); ++i)
        DrawText(gc, box.lines[i], false, colours.text, box.x + box.width / 2,
                 textTop + lineHeight * static_cast<double>(i + 1));
}

// The end of a line at point, which the line reaches going in direction (dx, dy).
void DrawEnd(wxGraphicsContext &gc, core::DrawnLine::End end, core::Point point, double dx, double dy,
             const wxColour &colour)
{
    using End = core::DrawnLine::End;
    const double length = std::hypot(dx, dy);
    if (end == End::None || length == 0)
        return;
    const double ux = dx / length, uy = dy / length; // along the line, toward the point
    const double px = -uy, py = ux;                  // across it
    gc.SetPen(wxPen(colour, 1.5));
    if (end == End::Arrow) {
        wxGraphicsPath arrow = gc.CreatePath();
        arrow.MoveToPoint(point.x, point.y);
        arrow.AddLineToPoint(point.x - ux * 10 + px * 5, point.y - uy * 10 + py * 5);
        arrow.AddLineToPoint(point.x - ux * 10 - px * 5, point.y - uy * 10 - py * 5);
        arrow.CloseSubpath();
        gc.SetBrush(wxBrush(colour));
        gc.DrawPath(arrow);
    } else if (end == End::One) {
        const double bx = point.x - ux * 8, by = point.y - uy * 8;
        gc.StrokeLine(bx + px * 6, by + py * 6, bx - px * 6, by - py * 6);
    } else if (end == End::Many) {
        const double bx = point.x - ux * 12, by = point.y - uy * 12;
        gc.StrokeLine(bx, by, point.x + px * 6, point.y + py * 6);
        gc.StrokeLine(bx, by, point.x, point.y);
        gc.StrokeLine(bx, by, point.x - px * 6, point.y - py * 6);
    }
}

void DrawLine(wxGraphicsContext &gc, const core::DrawnLine &line)
{
    if (line.points.size() < 2)
        return;
    const wxColour colour(0x37, 0x41, 0x51);
    wxPen pen(colour, 1.5);
    if (line.dashed)
        pen.SetStyle(wxPENSTYLE_SHORT_DASH);
    gc.SetPen(pen);
    wxGraphicsPath path = gc.CreatePath();
    path.MoveToPoint(line.points.front().x, line.points.front().y);
    for (std::size_t i = 1; i < line.points.size(); ++i)
        path.AddLineToPoint(line.points[i].x, line.points[i].y);
    gc.StrokePath(path);
    const auto &first = line.points[0], &second = line.points[1];
    DrawEnd(gc, line.start, first, first.x - second.x, first.y - second.y, colour);
    const auto &last = line.points.back(), &before = line.points[line.points.size() - 2];
    DrawEnd(gc, line.end, last, last.x - before.x, last.y - before.y, colour);
}

void DrawLabel(wxGraphicsContext &gc, const core::DrawnLine &line)
{
    if (line.label.empty())
        return;
    gc.SetFont(DiagramFont(false), wxColour(0x37, 0x41, 0x51));
    double width = 0, height = 0;
    gc.GetTextExtent(Utf8(line.label), &width, &height);
    gc.SetPen(*wxTRANSPARENT_PEN);
    gc.SetBrush(wxBrush(wxColour(255, 255, 255, 230)));
    gc.DrawRoundedRectangle(line.labelAt.x - width / 2 - 4, line.labelAt.y - height / 2 - 1, width + 8, height + 2, 3);
    gc.DrawText(Utf8(line.label), line.labelAt.x - width / 2, line.labelAt.y - height / 2);
}

} // namespace

core::MeasureText DiagramMeasure()
{
    // A context of the same kind as the one that draws, so that sizes match.
    auto image = std::make_shared<wxImage>(8, 8);
    std::shared_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(*image));
    return [image, gc](const std::string &text, bool bold) {
        gc->SetFont(DiagramFont(bold), *wxBLACK);
        double width = 0, height = 0;
        gc->GetTextExtent(Utf8(text.empty() ? std::string(" ") : text), &width, &height);
        return core::Size{text.empty() ? 0 : width, height};
    };
}

wxImage DrawDiagram(const core::Drawing &drawing, double scale)
{
    const int width = std::max(1, static_cast<int>(std::ceil(drawing.width * scale)));
    const int height = std::max(1, static_cast<int>(std::ceil(drawing.height * scale)));
    wxImage image(width, height);
    image.SetRGB(wxRect(0, 0, width, height), 255, 255, 255);
    {
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(image));
        if (!gc)
            return image;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
        gc->Scale(scale, scale);
        if (!drawing.title.empty()) {
            gc->SetFont(DiagramFont(true), wxColour(0x11, 0x18, 0x27));
            gc->DrawText(Utf8(drawing.title), 30, 30);
        }
        for (const core::DrawnGroup &group : drawing.groups) {
            gc->SetPen(wxPen(wxColour(0xD1, 0xD5, 0xDB), 1));
            gc->SetBrush(wxBrush(wxColour(0xF9, 0xFA, 0xFB)));
            gc->DrawRoundedRectangle(group.x, group.y, group.width, group.height, 8);
            gc->SetFont(DiagramFont(true), wxColour(0x4B, 0x55, 0x63));
            gc->DrawText(Utf8(group.title), group.x + 12, group.y + 8);
        }
        for (const core::DrawnLine &line : drawing.lines)
            DrawLine(*gc, line);
        for (const core::DrawnBox &box : drawing.boxes)
            DrawBox(*gc, box);
        for (const core::DrawnLine &line : drawing.lines)
            DrawLabel(*gc, line);
    } // the context writes into the image when it goes
    return image;
}

wxString SaveDiagramPng(const core::Drawing &drawing, const std::filesystem::path &file)
{
    if (!wxImage::FindHandler(wxBITMAP_TYPE_PNG))
        wxImage::AddHandler(new wxPNGHandler);
    const wxImage image = DrawDiagram(drawing, 2.0);
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    wxLogNull quiet; // the error is reported by the caller
    if (!image.IsOk() || !image.SaveFile(wxString(file.wstring()), wxBITMAP_TYPE_PNG))
        return "The image could not be saved to " + wxString(file.wstring()) + ".";
    return {};
}
