////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: Methods to work with file path strings
////////////////////////////////////////////////////////////////////////////

#ifndef _FILE_PATH__
#define _FILE_PATH__

#include <string>
#include <vector>

std::string GetHomeDir();
std::string GetAppPath();

bool EnsureDirExists(std::string &strDir);
std::string GetParentDir(const char *szPath);
std::string GetBaseName(const char *szPath);
std::string GetFileExt(const char *szPath);
std::string GetTempDirectory();

// Parse a drag-and-drop "text/uri-list" payload (or plain path lines)
// into local file paths. Handles file:///path, file://hostname/path
// (XDND sources such as ROX-Filer include the hostname), percent
// escapes, CRLF/LF lines, comment/empty lines and a missing final
// newline. Non-file URIs are skipped. nLength bounds the payload;
// pass -1 for a NUL-terminated string.
std::vector<std::string> ParseUriListFiles(const char *szData, int nLength);

void EnsureTerminated(std::string &strPath, char cDelimiter = '/');
void EnsureNotTerminated(std::string &strPath);
void EnsureExtension(std::string &strPath, const char *szExt);

#endif  //_FILE_PATH__
