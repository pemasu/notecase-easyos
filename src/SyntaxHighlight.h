////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: light syntax highlighting for Bash and C code notes
// (GtkTextTags only, no gtksourceview)
////////////////////////////////////////////////////////////////////////////

#ifndef SYNTAXHIGHLIGHT_H__
#define SYNTAXHIGHLIGHT_H__

#if _MSC_VER > 1000
#pragma once
#endif // _MSC_VER > 1000

#include <gtk/gtk.h>
#include <string>
#include <vector>

enum SyntaxLang
{
	SYNTAX_NONE = 0,
	SYNTAX_BASH,
	SYNTAX_C
};

enum SyntaxType
{
	SYN_KEYWORD = 0,
	SYN_STRING,
	SYN_COMMENT,
	SYN_NUMBER,
	SYN_PREPROC,	//C preprocessor line
	SYN_VARIABLE	//bash $VAR
};

//highlighted range: byte offsets in UTF-8 string
struct SyntaxToken
{
	int nStart;	//byte offset
	int nEnd;	//byte offset, exclusive
	int nType;	//SyntaxType
};

//map stored node language name to supported language.
//"bash"/"sh"/"shell" -> Bash, "c" -> C, anything else -> None
//(old gtksourceview language names in old documents keep working
//for these two, other old values simply show no highlighting)
SyntaxLang SyntaxLangFromName(const std::string& strName);

//simple tokenizer, not a parser. UTF-8 safe (non-ASCII bytes are
//treated as identifier characters, never split).
std::vector<SyntaxToken> SyntaxTokenize(const std::string& strText, SyntaxLang nLang);

//attach highlighter to the text view (creates tags early so that
//hyperlink/user formatting tags created later win on conflicts,
//and tracks buffer changes with debounce)
void syntax_init(GtkWidget *textview);

//set language of the currently displayed node and (re)highlight.
//SYNTAX_NONE removes all syntax tags.
void syntax_set_language(SyntaxLang nLang);
SyntaxLang syntax_get_language();

#endif // SYNTAXHIGHLIGHT_H__
