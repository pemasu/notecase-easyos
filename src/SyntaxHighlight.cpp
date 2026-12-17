////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: light syntax highlighting for Bash and C code notes
// (GtkTextTags only, no gtksourceview)
//
// Deliberately a simple tokenizer, not a parser: keywords, strings,
// comments, numbers, C preprocessor lines and bash variables.
// Known limits: bash heredocs and $(...) inside double quotes are
// coloured as plain string/text, C macro expansions are not parsed.
////////////////////////////////////////////////////////////////////////////

#include "SyntaxHighlight.h"
#include <glib.h>
#include <cstring>

SyntaxLang SyntaxLangFromName(const std::string& strName)
{
	if(strName == "bash" || strName == "sh" || strName == "shell")
		return SYNTAX_BASH;
	if(strName == "c")
		return SYNTAX_C;
	return SYNTAX_NONE;
}

static bool IsIdentStart(unsigned char c)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c >= 0x80;
}

static bool IsIdentChar(unsigned char c)
{
	return IsIdentStart(c) || (c >= '0' && c <= '9');
}

static bool IsDigit(unsigned char c)
{
	return c >= '0' && c <= '9';
}

static bool IsHexDigit(unsigned char c)
{
	return IsDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool InList(const char *szWord, const char *lstWords[])
{
	for(int i = 0; lstWords[i]; i++)
		if(0 == strcmp(szWord, lstWords[i]))
			return true;
	return false;
}

static void AddToken(std::vector<SyntaxToken>& lst, int nStart, int nEnd, int nType)
{
	if(nEnd <= nStart)
		return;
	SyntaxToken t;
	t.nStart = nStart;
	t.nEnd = nEnd;
	t.nType = nType;
	lst.push_back(t);
}

//scan a number starting at i, return end position
static int ScanNumber(const std::string& s, int i)
{
	int n = (int)s.size();
	if(s[i] == '0' && i + 1 < n && (s[i+1] == 'x' || s[i+1] == 'X')){
		i += 2;
		while(i < n && IsHexDigit((unsigned char)s[i]))
			i++;
	}
	else{
		while(i < n && (IsDigit((unsigned char)s[i]) || s[i] == '.'))
			i++;
		if(i < n && (s[i] == 'e' || s[i] == 'E')){
			int j = i + 1;
			if(j < n && (s[j] == '+' || s[j] == '-'))
				j++;
			if(j < n && IsDigit((unsigned char)s[j])){
				i = j;
				while(i < n && IsDigit((unsigned char)s[i]))
					i++;
			}
		}
	}
	//suffixes: u, l, f and combinations
	while(i < n && strchr("uUlLfF", s[i]))
		i++;
	return i;
}

static const char *g_lstCKeywords[] = {
	"if", "else", "for", "while", "do", "switch", "case", "default",
	"break", "continue", "return", "goto", "sizeof",
	"typedef", "struct", "union", "enum",
	"static", "const", "volatile", "extern", "inline", "restrict",
	"register", "auto", "signed", "unsigned",
	"void", "char", "short", "int", "long", "float", "double",
	"bool", "_Bool", "true", "false", "NULL",
	"size_t", "ssize_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t",
	"int8_t", "int16_t", "int32_t", "int64_t",
	NULL
};

static std::vector<SyntaxToken> TokenizeC(const std::string& s)
{
	std::vector<SyntaxToken> lst;
	int n = (int)s.size();
	int i = 0;
	bool bLineStart = true;	//only whitespace seen on this line
	while(i < n){
		unsigned char c = (unsigned char)s[i];
		if(c == '\n'){ bLineStart = true; i++; continue; }
		if(c == ' ' || c == '\t' || c == '\r'){ i++; continue; }

		//preprocessor line
		if(c == '#' && bLineStart){
			int nStart = i;
			while(i < n && s[i] != '\n'){
				if(s[i] == '\\' && i + 1 < n && s[i+1] == '\n')
					i++;	//line continuation
				i++;
			}
			AddToken(lst, nStart, i, SYN_PREPROC);
			continue;
		}
		bLineStart = false;

		//comments
		if(c == '/' && i + 1 < n && s[i+1] == '/'){
			int nStart = i;
			while(i < n && s[i] != '\n')
				i++;
			AddToken(lst, nStart, i, SYN_COMMENT);
			continue;
		}
		if(c == '/' && i + 1 < n && s[i+1] == '*'){
			int nStart = i;
			i += 2;
			while(i + 1 < n && !(s[i] == '*' && s[i+1] == '/'))
				i++;
			i = (i + 1 < n) ? i + 2 : n;
			AddToken(lst, nStart, i, SYN_COMMENT);
			continue;
		}

		//string / char literal
		if(c == '"' || c == '\''){
			int nStart = i;
			char chQuote = (char)c;
			i++;
			while(i < n && s[i] != chQuote && s[i] != '\n'){
				if(s[i] == '\\' && i + 1 < n)
					i++;
				i++;
			}
			if(i < n && s[i] == chQuote)
				i++;
			AddToken(lst, nStart, i, SYN_STRING);
			continue;
		}

		//number (not part of an identifier, handled below)
		if(IsDigit(c) || (c == '.' && i + 1 < n && IsDigit((unsigned char)s[i+1]))){
			int nEnd = ScanNumber(s, i);
			AddToken(lst, i, nEnd, SYN_NUMBER);
			i = nEnd;
			continue;
		}

		//identifier / keyword
		if(IsIdentStart(c)){
			int nStart = i;
			while(i < n && IsIdentChar((unsigned char)s[i]))
				i++;
			std::string strWord = s.substr(nStart, i - nStart);
			if(InList(strWord.c_str(), g_lstCKeywords))
				AddToken(lst, nStart, i, SYN_KEYWORD);
			continue;
		}

		i++;
	}
	return lst;
}

static const char *g_lstBashKeywords[] = {
	"if", "then", "else", "elif", "fi",
	"for", "while", "until", "do", "done",
	"case", "esac", "function", "select", "in", "time", "coproc",
	//common builtins
	"echo", "printf", "read", "local", "return", "export", "readonly",
	"declare", "typeset", "shift", "set", "unset", "source", "eval",
	"exec", "exit", "break", "continue", "test", "true", "false",
	"trap", "umask", "wait", "jobs", "fg", "bg", "kill", "cd", "pwd",
	"alias", "unalias", "getopts", "let", "pushd", "popd", "dirs",
	"history", "command", "builtin", "enable", "help", "logout",
	"suspend", "times", "type", "hash", "bind", "caller", "compgen",
	"complete", "compopt", "disown", "fc", "mapfile", "readarray",
	NULL
};

//scan bash variable starting at '$', return end position (== i if none)
static int ScanBashVariable(const std::string& s, int i)
{
	int n = (int)s.size();
	if(i + 1 >= n)
		return i;
	unsigned char c = (unsigned char)s[i+1];
	if(c == '{'){
		int j = i + 2;
		while(j < n && s[j] != '}' && s[j] != '\n')
			j++;
		if(j < n && s[j] == '}')
			return j + 1;
		return i;
	}
	if(IsIdentStart(c) && c < 0x80){
		int j = i + 1;
		while(j < n && IsIdentChar((unsigned char)s[j]) && (unsigned char)s[j] < 0x80)
			j++;
		return j;
	}
	//special parameters: $0-$9, $@, $*, $#, $?, $$, $!, $-, $_
	if(IsDigit(c) || strchr("@*#?$!-_", c))
		return i + 2;
	return i;
}

static std::vector<SyntaxToken> TokenizeBash(const std::string& s)
{
	std::vector<SyntaxToken> lst;
	int n = (int)s.size();
	int i = 0;
	while(i < n){
		unsigned char c = (unsigned char)s[i];

		//comment: # at start or after whitespace/separator
		if(c == '#' && (i == 0 || strchr(" \t\n;|&()", s[i-1]))){
			int nStart = i;
			while(i < n && s[i] != '\n')
				i++;
			AddToken(lst, nStart, i, SYN_COMMENT);
			continue;
		}

		//single-quoted string: literal, may span lines
		if(c == '\''){
			int nStart = i;
			i++;
			while(i < n && s[i] != '\'')
				i++;
			if(i < n)
				i++;
			AddToken(lst, nStart, i, SYN_STRING);
			continue;
		}

		//double-quoted string: variables inside highlighted separately
		if(c == '"'){
			int nSegStart = i;
			i++;
			while(i < n && s[i] != '"'){
				if(s[i] == '\\' && i + 1 < n){
					i += 2;
					continue;
				}
				if(s[i] == '$'){
					int nVarEnd = ScanBashVariable(s, i);
					if(nVarEnd > i){
						AddToken(lst, nSegStart, i, SYN_STRING);
						AddToken(lst, i, nVarEnd, SYN_VARIABLE);
						i = nVarEnd;
						nSegStart = i;
						continue;
					}
				}
				i++;
			}
			if(i < n)
				i++;	//closing quote
			AddToken(lst, nSegStart, i, SYN_STRING);
			continue;
		}

		//variable
		if(c == '$'){
			int nVarEnd = ScanBashVariable(s, i);
			if(nVarEnd > i){
				AddToken(lst, i, nVarEnd, SYN_VARIABLE);
				i = nVarEnd;
				continue;
			}
			i++;
			continue;
		}

		//number as separate word
		if(IsDigit(c) && (i == 0 || !IsIdentChar((unsigned char)s[i-1]))){
			int nEnd = ScanNumber(s, i);
			//only if the number is not glued to a word (e.g. file1, 2>/dev/null is ok)
			if(nEnd >= n || !IsIdentStart((unsigned char)s[nEnd])){
				AddToken(lst, i, nEnd, SYN_NUMBER);
				i = nEnd;
				continue;
			}
			i = nEnd;
			continue;
		}

		//word / keyword
		if(IsIdentStart(c)){
			int nStart = i;
			while(i < n && IsIdentChar((unsigned char)s[i]))
				i++;
			std::string strWord = s.substr(nStart, i - nStart);
			if(InList(strWord.c_str(), g_lstBashKeywords))
				AddToken(lst, nStart, i, SYN_KEYWORD);
			continue;
		}

		i++;
	}
	return lst;
}

std::vector<SyntaxToken> SyntaxTokenize(const std::string& strText, SyntaxLang nLang)
{
	if(nLang == SYNTAX_C)
		return TokenizeC(strText);
	if(nLang == SYNTAX_BASH)
		return TokenizeBash(strText);
	return std::vector<SyntaxToken>();
}

//
// GtkTextTag application (display only: applying/removing tags does
// not emit "changed", does not set the buffer modified flag and does
// not enter the undo history, which tracks insert/delete only)
//

static GtkWidget *g_pTextView = NULL;
static SyntaxLang g_nLang = SYNTAX_NONE;
static guint g_nTimer = 0;

static const char *g_lstTagNames[] = {
	"syntax-keyword", "syntax-string", "syntax-comment",
	"syntax-number", "syntax-preproc", "syntax-variable"
};

static void CreateTags(GtkTextBuffer *buffer)
{
	GtkTextTagTable *table = gtk_text_buffer_get_tag_table(buffer);
	if(gtk_text_tag_table_lookup(table, g_lstTagNames[SYN_KEYWORD]))
		return;	//already created
	//created once at startup, before hyperlink/user formatting tags,
	//so those later tags win on foreground conflicts. No underline
	//or background is set, so the spellcheck underline is unaffected.
	//colour only: bold/italic change text metrics, rewrap long
	//script lines and can feed layout/scroll invalidation
	gtk_text_buffer_create_tag(buffer, g_lstTagNames[SYN_KEYWORD],
		"foreground", "#0000cc", NULL);
	gtk_text_buffer_create_tag(buffer, g_lstTagNames[SYN_STRING],
		"foreground", "#a31515", NULL);
	gtk_text_buffer_create_tag(buffer, g_lstTagNames[SYN_COMMENT],
		"foreground", "#008000", NULL);
	gtk_text_buffer_create_tag(buffer, g_lstTagNames[SYN_NUMBER],
		"foreground", "#b85c00", NULL);
	gtk_text_buffer_create_tag(buffer, g_lstTagNames[SYN_PREPROC],
		"foreground", "#800080", NULL);
	gtk_text_buffer_create_tag(buffer, g_lstTagNames[SYN_VARIABLE],
		"foreground", "#006666", NULL);
}

static void ClearMarks()
{
	if(!g_pTextView)
		return;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(g_pTextView));
	GtkTextIter start, end;
	gtk_text_buffer_get_bounds(buffer, &start, &end);
	for(int i = 0; i < 6; i++)
		gtk_text_buffer_remove_tag_by_name(buffer, g_lstTagNames[i], &start, &end);
}

static void ApplyHighlight()
{
	if(!g_pTextView || g_nLang == SYNTAX_NONE)
		return;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(g_pTextView));
	GtkTextIter start, end;
	gtk_text_buffer_get_bounds(buffer, &start, &end);
	gchar *szText = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
	if(!szText)
		return;
	std::string strText(szText);
	g_free(szText);
	if(strText.size() > 512 * 1024)
		return;	//very large node: skip rather than lag the editor

	CreateTags(buffer);
	ClearMarks();
	std::vector<SyntaxToken> lst = SyntaxTokenize(strText, g_nLang);
	//tokens are in increasing byte order: convert byte offsets to
	//char offsets incrementally. Converting each token from the
	//start of the string is quadratic and froze large script
	//nodes (65 kB net-setup.sh) on import/node switch.
	int nLastByte = 0;
	int nLastChar = 0;
	for(size_t i = 0; i < lst.size(); i++){
		if(lst[i].nStart < nLastByte){ nLastByte = 0; nLastChar = 0; }
		int nCharStart = nLastChar + (int)g_utf8_pointer_to_offset(
			strText.c_str() + nLastByte, strText.c_str() + lst[i].nStart);
		int nCharEnd = nCharStart + (int)g_utf8_pointer_to_offset(
			strText.c_str() + lst[i].nStart, strText.c_str() + lst[i].nEnd);
		nLastByte = lst[i].nEnd;
		nLastChar = nCharEnd;
		GtkTextIter itStart, itEnd;
		gtk_text_buffer_get_iter_at_offset(buffer, &itStart, nCharStart);
		gtk_text_buffer_get_iter_at_offset(buffer, &itEnd, nCharEnd);
		gtk_text_buffer_apply_tag_by_name(buffer, g_lstTagNames[lst[i].nType], &itStart, &itEnd);
	}
}

static gboolean HighlightIdle(gpointer)
{
	g_nTimer = 0;
	ApplyHighlight();
	return FALSE;
}

static void ScheduleHighlight(int nDelayMs = 400)
{
	if(g_nTimer)
		g_source_remove(g_nTimer);
	g_nTimer = g_timeout_add(nDelayMs, HighlightIdle, NULL);
}

static void OnBufferChanged(GtkTextBuffer*, gpointer)
{
	if(g_nLang != SYNTAX_NONE)
		ScheduleHighlight();
}

void syntax_init(GtkWidget *textview)
{
	g_pTextView = textview;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(textview));
	CreateTags(buffer);
	g_signal_connect(buffer, "changed", G_CALLBACK(OnBufferChanged), NULL);
}

void syntax_set_language(SyntaxLang nLang)
{
	g_nLang = nLang;
	if(g_nTimer){ g_source_remove(g_nTimer); g_nTimer = 0; }
	if(g_nLang == SYNTAX_NONE)
		ClearMarks();
	else
		//never synchronously inside node switch / RefreshTextFormat:
		//let the window paint first, then colour in idle. Repeated
		//calls (paste/format refresh) coalesce into one pass.
		ScheduleHighlight(50);
}

SyntaxLang syntax_get_language()
{
	return g_nLang;
}
