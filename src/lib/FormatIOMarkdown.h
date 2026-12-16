////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: Implements Markdown format I/O (reading and writing)
////////////////////////////////////////////////////////////////////////////

#ifndef FormatIOMarkdown_H__
#define FormatIOMarkdown_H__

#include "FormatIOBase.h"

class FormatIO_Markdown : public FormatIO_Base
{
public:
	FormatIO_Markdown();
	virtual ~FormatIO_Markdown();

	virtual int Load(const char *szFile, NoteDocument &doc);
	virtual int Save(const char *szFile, NoteDocument &doc);
	virtual int GetFormat(){ return FORMAT_MARKDOWN; };
};

#endif
