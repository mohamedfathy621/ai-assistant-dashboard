#pragma once

#include "core/Diagrams.h"

#include <wx/image.h>
#include <wx/string.h>

#include <filesystem>

// Draws the diagrams laid out by core as images, with wxWidgets' own
// graphics: no other library, and nothing is sent anywhere.

// Measures text in the fonts the diagrams are drawn with.
core::MeasureText DiagramMeasure();
// The drawing on a white background; scale 2 makes it sharper.
wxImage DrawDiagram(const core::Drawing &drawing, double scale = 1.0);
// Saves it as a PNG image, drawn at twice the size. Returns an error, or empty.
wxString SaveDiagramPng(const core::Drawing &drawing, const std::filesystem::path &file);
