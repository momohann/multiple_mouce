// Opening documents, folders and programs through the Windows shell.
#pragma once

#include <string>

#include "platform/Win.h"

namespace mm {

// ShellExecute through Explorer (the desktop's shell), so what starts runs with the
// signed-in user's normal rights even when we run elevated or carry UI Access.
// False when Explorer is not running or refuses. Initializes COM itself.
bool shellExecuteAsUser(const std::wstring& file, const std::wstring& args, const std::wstring& dir);

// Opens a document, folder or program with the user's default handler. When this
// process has more rights than the user (administrator or UI Access), it asks Explorer
// first, so the browser or folder window does not inherit those rights.
bool shellOpen(HWND owner, const std::wstring& file, const std::wstring& args = {});

}  // namespace mm
