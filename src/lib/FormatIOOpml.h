////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: Implements OPML format I/O (reading and writing)
////////////////////////////////////////////////////////////////////////////

#ifndef FormatIOOpml_H__
#define FormatIOOpml_H__

#include "FormatIOBase.h"

class FormatIO_Opml : public FormatIO_Base
{
public:
	FormatIO_Opml();
	virtual ~FormatIO_Opml();

	virtual int Load(const char *szFile, NoteDocument &doc);
	virtual int Save(const char *szFile, NoteDocument &doc);
	virtual int GetFormat(){ return FORMAT_OPML; };
};

#endif
