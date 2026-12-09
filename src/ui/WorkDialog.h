#pragma once

#include <wx/string.h>

#include <functional>
#include <stop_token>

class wxWindow;

// Runs work on another thread behind a small window with a Cancel button, so the
// app stays responsive. Returns false if the user cancelled. Exceptions that the
// work throws are passed on. The work must not use any windows itself.
bool RunWithProgress(wxWindow *parent, const wxString &title, const wxString &message,
                     const std::function<void(std::stop_token)> &work);

// The window's name, for the tests.
extern const char *const kWorkDialogName;
