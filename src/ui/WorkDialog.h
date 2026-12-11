#pragma once

#include <wx/string.h>

#include <functional>
#include <stop_token>

class wxWindow;

// Runs work on another thread behind a small window with a Stop button, and
// returns when the work ends. Other windows are disabled meanwhile, except what
// the work observer keeps usable. Returns false if the user stopped the work.
// Exceptions that the work throws are passed on. The work must not use any
// windows itself.
bool RunWithProgress(wxWindow *parent, const wxString &title, const wxString &message,
                     const std::function<void(std::stop_token)> &work);

// Whether work is running now.
bool IsWorkRunning();

// Told when work starts and ends, so that a window can keep parts of itself
// usable while the work runs, such as a way to stop it.
class WorkObserver
{
public:
    virtual ~WorkObserver() = default;
    // stop ends the work early; it can be called until WorkEnded.
    virtual void WorkStarted(std::function<void()> stop) = 0;
    virtual void WorkEnded() = 0;
};

// There is at most one observer. Pass nullptr to remove it.
void SetWorkObserver(WorkObserver *observer);
WorkObserver *GetWorkObserver();

// The window's name, for the tests.
extern const char *const kWorkDialogName;
