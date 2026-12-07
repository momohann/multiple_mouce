// Removing MultiMouse from a PC without leaving files behind.
//
// A running program cannot delete its own file, and the uninstall runs from the very
// files it removes. Three plain Windows mechanisms take care of that (no command
// shell, no scheduled scripts):
// - a running program file can be renamed: files in use are moved out of the folder
//   being removed into a "parking" folder in %TEMP%, so the folder itself goes now;
// - the temporary copy that carries out the uninstall is opened with
//   FILE_FLAG_DELETE_ON_CLOSE before it starts and inherits that handle. Windows only
//   deletes a program file that no longer runs, and a process closes its handles
//   before it stops running from its file, so as it exits the copy hands the handle
//   to timeout.exe (part of Windows), which only waits a few seconds: when that ends,
//   Windows deletes the file;
// - with administrator rights, what is still in use is also registered for removal
//   at the next restart (MoveFileEx), in case it is in use until then.
#pragma once

#include <string>

#include "platform/Win.h"

namespace mm::file_removal {

// File name prefix of everything the uninstall puts in %TEMP%.
inline constexpr const wchar_t* kTempPrefix = L"MultiMouse-Uninstall-";

// Deletes the folder and everything in it. Links (junctions, symbolic links) inside
// are removed as links: what they point to is never touched, and each folder is held
// open while it is emptied so that nobody can swap it for a link in between.
// Returns true when the folder is gone (or was not there).
bool removeTree(const std::wstring& dir);
// The same, but only when the folder is reached without any link on the way: for
// folders of other users, who could point a folder of theirs somewhere else.
bool removeTreeIfReal(const std::wstring& dir);

// Deletes the file; when it is in use, moves it into `parkDir` (created on demand
// inside %TEMP%) and, elevated, registers it for removal at the next restart.
// Returns true when the file is no longer at `path`.
bool removeOrPark(const std::wstring& path, std::wstring& parkDir);

// A new, empty folder %TEMP%\MultiMouse-Uninstall-<tag>-<n> that this process created
// (never one that was already there); empty on failure.
std::wstring newTempDir(const wchar_t* tag);

// Starts a copy of this program with `args` (after the program path). Windows deletes
// the copy's file when the copy exits. `inheritExtra`: one more handle the copy
// inherits (may be nullptr). Elevated, only administrators may change the copy.
// Returns false when the copy could not be started.
bool startSelfDeletingCopy(const std::wstring& args, HANDLE inheritExtra, PROCESS_INFORMATION& pi);

// Deletes what earlier uninstalls left in %TEMP% (parked files, copies, setup logs)
// as far as it is no longer in use. `keepLogs`: leave the setup logs.
void sweepTemp(bool keepLogs);

// Called by such a copy as the last thing before it exits: arranges that Windows
// deletes its file once it has exited (nothing happens in any other program).
void finishSelfDeletingCopy();

// Waits (at most timeoutMs) until the process `pid` has exited.
void waitForProcess(DWORD pid, DWORD timeoutMs);

}  // namespace mm::file_removal
