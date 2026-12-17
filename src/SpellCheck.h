////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: spellchecking for the text editor (enchant, optional)
////////////////////////////////////////////////////////////////////////////

#ifndef SPELLCHECK_H__
#define SPELLCHECK_H__

#if _MSC_VER > 1000
#pragma once
#endif // _MSC_VER > 1000

#include <gtk/gtk.h>
#include <string>
#include <vector>

//word found in text: byte offsets in UTF-8 string
struct SpellWord
{
	int nStart;	//byte offset
	int nEnd;	//byte offset, exclusive
	std::string strWord;
};

//split UTF-8 text into words worth checking.
//letters (incl. a-umlaut etc.) form words, apostrophe/hyphen inside
//a word are kept. Words containing digits or part of a URL are skipped.
std::vector<SpellWord> SpellSplitWords(const std::string& strText);

#ifdef HAVE_ENCHANT
//attach spellchecker to the text view (buffer change tracking)
void spellcheck_init(GtkWidget *textview);
//enable/disable; returns false (with message shown) if no dictionary
bool spellcheck_set_enabled(bool bEnable);
bool spellcheck_is_enabled();
//add suggestion items to context menu if clicked word is misspelled
void spellcheck_populate_popup(GtkWidget *textview, GtkMenu *menu, int nOffset);
#endif

#endif // SPELLCHECK_H__
