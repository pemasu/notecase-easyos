NoteCase 1.9.8 revived for EasyOS Excalibur

This is the open source NoteCase 1.9.8 (BSD licence) with Barry Kauler's
two OpenEmbedded patches applied (01 gcc44 fix, 02 gtksourceview version
check), plus the changes below. The aim was to make NoteCase compile
and run natively on EasyOS Excalibur (Devuan/Debian 13 Trixie base)
without heavy extra dependencies, and to add a few usability features.

The big change: GtkSourceView removed, native GtkTextView only
---------------------------------------------------------------
The original code could use GtkSourceView as the editor, but
gtksourceview-2.0 was removed from Debian years ago and is not in
Excalibur. Compiling it separately would drag in a large dependency
tree just for a notes editor.

So the GtkSourceView option was removed completely, not just switched
off. The editor is now GTK2's own native GtkTextView/GtkTextBuffer.
Everything essential already ran on GtkTextBuffer: undo/redo, search
and replace, hyperlinks, embedded pictures, attachments and word wrap.

Removed along the way (467 lines net):
- All HAVE_GTKSOURCEVIEW code paths
- All HAVE_GNOME_VFS code paths (gnome-vfs is also long gone;
  the mime.types/mailcap fallback that was actually in use remains)
- The "make updatesrc" step, which sed-edited config.h on every
  build and caused a race with parallel make. Plain "make" now works
  from a clean tree and the build no longer modifies source files.
- Makefile autodetection for gtksourceview/gnome-vfs

Features lost in the GtkSourceView removal:
- Syntax highlighting for arbitrary languages (Bash and C are
  covered by the light replacement below)
- Per-node "Source Language" selection beyond None/Bash/C (the
  field is kept in the document format, so old documents open
  unchanged)

Build fixes for current gcc/ld:
- ExecuteFile.cpp: mutable member, missing return in operator=
- Makefile: link against x11 (eggtrayicon uses XFlush directly)

Features added
--------------
- Word wrap on by default for new users, GTK_WRAP_WORD_CHAR so long
  words and URLs wrap too. View > Wrap still toggles it.
- Markdown export and import. Headings become nodes, node text
  follows. Round-trip preserves tree depth beyond 6 levels.
- OPML 2.0 export and import, outline nesting with _note text.
- Spellchecking via enchant, loaded with dlopen at run time:
  no enchant headers or library are needed to build or to start
  NoteCase, and there is no hard dependency. View > Spellcheck
  activates as soon as libenchant-2 and a dictionary are
  installed; without them the menu item stays but enabling it
  shows a message and unchecks itself. Misspelled words get a
  red wavy underline, right-click offers up to 8 suggestions.
  Only the visible text range is checked (scrolling checks the
  new range), and code nodes (Bash/C) are not spellchecked.
  Language from locale; Finnish works with
  libenchant-2-voikko + voikko-fi (Debian has no hunspell-fi).
- Embedded pictures scale to the text view width, display only.
  The original picture in the document is untouched, saving and
  "Save picture" keep original quality. Resizing the window
  rescales the pictures.
- Light syntax highlighting for Bash and C only, using GtkTextTags
  (keywords, strings, comments, numbers, C preprocessor lines,
  Bash variables). Per-node choice in Node Properties > Source
  language: None / Bash / C. This is a reduced replacement for the
  lost GtkSourceView highlighting: two languages, simple tokenizer,
  not a parser. Geany is still the better code editor.
  Highlighting covers the visible range only, so large code
  nodes stay responsive; scrolling highlights the new range.
- Line numbers in the left margin, View > Line Numbers
  (default off, setting stored in the INI file). Drawn into the
  GtkTextView left border window with theme colors, right
  aligned, margin width follows the line count (minimum four
  digits). Only the visible lines are drawn, so large nodes
  stay responsive; a wrapped paragraph is numbered on its
  first display row only.
- Script import: File > Import recognises .sh/.bash and .c/.h
  files and sets the language automatically. Extensionless scripts
  (the EasyOS style) are recognised by their shebang line
  (#!/bin/sh, #!/bin/bash, #!/usr/bin/env bash, busybox variants),
  so highlighting works immediately with no manual steps.

Unchanged from the original: document format, encryption,
attachments, embedded pictures, hyperlinks, HTML/txt export,
undo/redo.

Tested on EasyOS Excalibur: compiles with make -j$(nproc), open,
create node, paste text, save and reopen, attachments, hyperlinks,
Markdown/OPML export and import, Finnish spellcheck, picture
scaling, Bash/C highlighting, script import and line
numbers all work.
