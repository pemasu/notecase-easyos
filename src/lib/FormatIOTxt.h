////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: Implements plain text and shell/C/Python source format I/O
////////////////////////////////////////////////////////////////////////////

#ifndef FormatIOTxt_H__
#define FormatIOTxt_H__

#include "FormatIOBase.h"

// True if the file starts with a shell or Python shebang line
// (#!/bin/sh, #!/bin/bash, #!/usr/bin/env bash, busybox sh,
// #!/usr/bin/env python3, ...).
// Used to import extensionless EasyOS scripts without asking.
bool TxtHasScriptShebang(const char *szFile);

class FormatIO_Txt : public FormatIO_Base
{
public:
	FormatIO_Txt();
	virtual ~FormatIO_Txt();

	virtual int Load(const char *szFile, NoteDocument &doc);
	virtual int Save(const char *szFile, NoteDocument &doc);
	virtual int GetFormat(){ return FORMAT_TXT; };
};

#endif
