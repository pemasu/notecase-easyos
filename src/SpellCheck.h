////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: spellchecking for the text editor (enchant loaded with dlopen)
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

//attach spellchecker to the text view (buffer change tracking)
void spellcheck_init(GtkWidget *textview);
//enable/disable; returns false (with message shown) if libenchant-2
//or a dictionary is missing (enchant is loaded with dlopen)
bool spellcheck_set_enabled(bool bEnable);
bool spellcheck_is_enabled();
//tell the spellchecker the displayed node is code (bash/c) or
//plain text. Code nodes are not checked and their marks are
//removed; plain nodes are rechecked (visible range only).
void spellcheck_set_code_node(bool bCodeNode);
//add suggestion items to context menu if clicked word is misspelled
void spellcheck_populate_popup(GtkWidget *textview, GtkMenu *menu, int nOffset);

#endif // SPELLCHECK_H__
