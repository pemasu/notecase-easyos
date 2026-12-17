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
//one installed dictionary: enchant tag (fi, en_US) and menu label
struct SpellLanguage
{
	std::string strTag;
	std::string strLabel;
};

//attach spellchecker to the text view (buffer change tracking)
void spellcheck_init(GtkWidget *textview);
//enable/disable; returns false (with message shown) if no dictionary
bool spellcheck_set_enabled(bool bEnable);
bool spellcheck_is_enabled();
//installed dictionaries, sorted by label, duplicates removed
std::vector<SpellLanguage> spellcheck_list_languages();
//current language setting: "" = Auto (system locale), else dictionary tag
std::string spellcheck_get_language();
//set language setting ("" = Auto). If spellcheck is enabled the
//dictionary is reopened and the visible node rechecked. If a selected
//dictionary no longer exists, falls back to Auto and strActualSetting
//returns "" (one notice is shown). Returns false if no dictionary
//could be opened at all (previous dictionary/setting kept).
bool spellcheck_set_language(const std::string& strSetting,
                             std::string& strActualSetting);
//add suggestion items to context menu if clicked word is misspelled
void spellcheck_populate_popup(GtkWidget *textview, GtkMenu *menu, int nOffset);
//source-code nodes (bash/c/python/...) are not spellchecked:
//checking a large script word by word is slow and mostly noise
void spellcheck_set_source_language(const std::string& strLanguage);
#endif

#endif // SPELLCHECK_H__
