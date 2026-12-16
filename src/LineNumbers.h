////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: line numbers in the text editor left margin
////////////////////////////////////////////////////////////////////////////

#ifndef LINENUMBERS_H__
#define LINENUMBERS_H__

#if _MSC_VER > 1000
#pragma once
#endif // _MSC_VER > 1000

#include <gtk/gtk.h>

//attach line number drawing to the text view (left border window).
//Only the visible lines are drawn, so large nodes stay responsive.
void linenumbers_init(GtkWidget *textview);
//show/hide the line numbers; hiding removes the border window
//again, so the text moves back to its original position
void linenumbers_set_enabled(bool bEnable);
bool linenumbers_is_enabled();

#endif // LINENUMBERS_H__
