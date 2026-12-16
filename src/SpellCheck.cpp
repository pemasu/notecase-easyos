////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: spellchecking for the text editor (enchant loaded with dlopen)
////////////////////////////////////////////////////////////////////////////

#include "SpellCheck.h"
#include <algorithm>
#include <glib.h>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <sys/types.h>
#include "interface.h"
#include "support.h"

//enchant is loaded at run time with dlopen, so the binary starts
//without libenchant-2 installed and no enchant headers are needed
//to compile. Spellchecking becomes available as soon as the
//library (and a dictionary) is installed.
struct EnchantBroker;
struct EnchantDict;
typedef EnchantBroker* (*EnchantBrokerInitFn)();
typedef int (*EnchantBrokerDictExistsFn)(EnchantBroker*, const char*);
typedef EnchantDict* (*EnchantBrokerRequestDictFn)(EnchantBroker*, const char*);
typedef int (*EnchantDictCheckFn)(EnchantDict*, const char*, ssize_t);
typedef char** (*EnchantDictSuggestFn)(EnchantDict*, const char*, ssize_t, size_t*);
typedef void (*EnchantDictFreeStringListFn)(EnchantDict*, char**);

struct EnchantApi
{
	void *pHandle;
	EnchantBrokerInitFn broker_init;
	EnchantBrokerDictExistsFn broker_dict_exists;
	EnchantBrokerRequestDictFn broker_request_dict;
	EnchantDictCheckFn dict_check;
	EnchantDictSuggestFn dict_suggest;
	EnchantDictFreeStringListFn dict_free_string_list;
};
static EnchantApi g_enchant = { NULL, NULL, NULL, NULL, NULL, NULL, NULL };

//load libenchant-2 and resolve symbols; failure is not cached, so
//installing the library while NoteCase runs is picked up on the
//next attempt to enable spellchecking
static bool LoadEnchant()
{
	if(g_enchant.pHandle)
		return true;
	void *pHandle = dlopen("libenchant-2.so.2", RTLD_NOW | RTLD_LOCAL);
	if(!pHandle)
		pHandle = dlopen("libenchant-2.so", RTLD_NOW | RTLD_LOCAL);
	if(!pHandle)
		return false;
	EnchantApi api;
	api.pHandle = pHandle;
	*(void**)(&api.broker_init) = dlsym(pHandle, "enchant_broker_init");
	*(void**)(&api.broker_dict_exists) = dlsym(pHandle, "enchant_broker_dict_exists");
	*(void**)(&api.broker_request_dict) = dlsym(pHandle, "enchant_broker_request_dict");
	*(void**)(&api.dict_check) = dlsym(pHandle, "enchant_dict_check");
	*(void**)(&api.dict_suggest) = dlsym(pHandle, "enchant_dict_suggest");
	*(void**)(&api.dict_free_string_list) = dlsym(pHandle, "enchant_dict_free_string_list");
	if(!api.broker_init || !api.broker_dict_exists || !api.broker_request_dict ||
	   !api.dict_check || !api.dict_suggest || !api.dict_free_string_list){
		dlclose(pHandle);
		return false;
	}
	g_enchant = api;
	return true;
}

//decode one UTF-8 character, return codepoint and byte length (0 if invalid)
static int Utf8Decode(const std::string& s, int nPos, int& nLen)
{
	unsigned char c = (unsigned char)s[nPos];
	if(c < 0x80){ nLen = 1; return c; }
	if((c & 0xE0) == 0xC0 && nPos + 1 < (int)s.size()){
		nLen = 2;
		return ((c & 0x1F) << 6) | (s[nPos+1] & 0x3F);
	}
	if((c & 0xF0) == 0xE0 && nPos + 2 < (int)s.size()){
		nLen = 3;
		return ((c & 0x0F) << 12) | ((s[nPos+1] & 0x3F) << 6) | (s[nPos+2] & 0x3F);
	}
	if((c & 0xF8) == 0xF0 && nPos + 3 < (int)s.size()){
		nLen = 4;
		return ((c & 0x07) << 18) | ((s[nPos+1] & 0x3F) << 12) | ((s[nPos+2] & 0x3F) << 6) | (s[nPos+3] & 0x3F);
	}
	nLen = 1;
	return -1;
}

static bool IsLetter(int nCp)
{
	if((nCp >= 'A' && nCp <= 'Z') || (nCp >= 'a' && nCp <= 'z'))
		return true;
	//Latin-1 letters incl. a-umlaut, o-umlaut, a-ring (exclude multiplication/division signs)
	if(nCp >= 0xC0 && nCp <= 0xFF && nCp != 0xD7 && nCp != 0xF7)
		return true;
	//Latin Extended-A
	if(nCp >= 0x100 && nCp <= 0x17F)
		return true;
	return false;
}

std::vector<SpellWord> SpellSplitWords(const std::string& strText)
{
	std::vector<SpellWord> lst;
	int nSize = (int)strText.size();
	int i = 0;
	while(i < nSize){
		int nLen = 1;
		int nCp = Utf8Decode(strText, i, nLen);
		if(!IsLetter(nCp)){
			i += nLen;
			continue;
		}
		//start of a word: consume letters, digits and inner ' or -
		int nStart = i;
		bool bHasDigit = false;
		while(i < nSize){
			int nCp2 = Utf8Decode(strText, i, nLen);
			if(IsLetter(nCp2)){
				i += nLen;
			}
			else if(nCp2 >= '0' && nCp2 <= '9'){
				bHasDigit = true;
				i += nLen;
			}
			else if((nCp2 == '\'' || nCp2 == '-') && i + nLen < nSize){
				//keep only if followed by a letter
				int nLen2 = 1;
				int nCp3 = Utf8Decode(strText, i + nLen, nLen2);
				if(IsLetter(nCp3))
					i += nLen;
				else
					break;
			}
			else
				break;
		}
		if(bHasDigit)
			continue;	//skip words with digits (versions, codes)
		//skip URL parts: preceded by :// or followed by ://
		if(nStart >= 3 && strText.compare(nStart - 3, 3, "://") == 0)
			continue;
		if(i + 3 <= nSize && strText.compare(i, 3, "://") == 0)
			continue;
		//skip URL/path parts: word right after '/' or '.' with no space
		if(nStart > 0 && (strText[nStart-1] == '/' || strText[nStart-1] == '.'))
			continue;
		if(i < nSize && strText[i] == '.' && i + 1 < nSize && IsLetter(Utf8Decode(strText, i + 1, nLen)))
			continue;	//domain/file name part
		//skip single letters
		if(i - nStart < 2)
			continue;
		SpellWord w;
		w.nStart = nStart;
		w.nEnd = i;
		w.strWord = strText.substr(nStart, i - nStart);
		lst.push_back(w);
	}
	return lst;
}


static GtkWidget *g_pTextView = NULL;
static EnchantBroker *g_pBroker = NULL;
static EnchantDict *g_pDict = NULL;
static std::string g_strLang;
static bool g_bEnabled = false;
static bool g_bCodeNode = false;	//bash/c node: no spellchecking
static guint g_nTimer = 0;
static unsigned int g_nBufferGen = 0;   //bumped on every buffer change
static unsigned int g_nCheckedGen = 0;  //generation of last completed pass
static int g_nCheckedStart = -1;        //range of last completed pass
static int g_nCheckedEnd = -1;
static gdouble g_dLastScroll = -1;      //scroll/size dedup
static int g_nLastAllocW = -1;
static int g_nLastAllocH = -1;

static GtkTextTag *GetSpellTag(GtkTextBuffer *buffer)
{
	GtkTextTagTable *table = gtk_text_buffer_get_tag_table(buffer);
	GtkTextTag *tag = gtk_text_tag_table_lookup(table, "spellcheck-error");
	if(!tag){
		tag = gtk_text_buffer_create_tag(buffer, "spellcheck-error",
			"underline", PANGO_UNDERLINE_ERROR,
			NULL);
		//red underline via foreground of underline is not a GTK2 property;
		//PANGO_UNDERLINE_ERROR is drawn red by GTK itself
	}
	return tag;
}

static void ClearMarksRange(GtkTextIter *pStart, GtkTextIter *pEnd)
{
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(g_pTextView));
	gtk_text_buffer_remove_tag_by_name(buffer, "spellcheck-error", pStart, pEnd);
}

static void ClearMarks()
{
	if(!g_pTextView)
		return;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(g_pTextView));
	GtkTextIter start, end;
	gtk_text_buffer_get_bounds(buffer, &start, &end);
	ClearMarksRange(&start, &end);
}

//visible text range plus a few lines of margin, snapped to line
//boundaries so words/tokens at the edge are not split. Only this
//range is processed: in a large node, checking the
//whole text on every edit made typing lag. Scrolling schedules a
//new pass for the newly visible range (debounced like edits).

static void GetVisibleRange(GtkWidget *textview, GtkTextIter *pStart, GtkTextIter *pEnd)
{
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(textview));
	GdkRectangle rect;
	gtk_text_view_get_visible_rect(GTK_TEXT_VIEW(textview), &rect);
	if(rect.width <= 1 || rect.height <= 1){
		//not laid out yet: first lines for now, the size-allocate
		//and scroll handlers schedule a proper pass later
		gtk_text_buffer_get_start_iter(buffer, pStart);
		*pEnd = *pStart;
		gtk_text_iter_forward_lines(pEnd, 50);
		gtk_text_iter_forward_to_line_end(pEnd);
		return;
	}
	gtk_text_view_get_line_at_y(GTK_TEXT_VIEW(textview), pStart, rect.y, NULL);
	gtk_text_view_get_line_at_y(GTK_TEXT_VIEW(textview), pEnd,
		rect.y + rect.height - 1, NULL);
	int nVisStart = gtk_text_iter_get_offset(pStart);
	int nVisEnd = gtk_text_iter_get_offset(pEnd);
	gtk_text_iter_backward_lines(pStart, 5);
	gtk_text_iter_set_line_offset(pStart, 0);
	gtk_text_iter_forward_lines(pEnd, 5);
	gtk_text_iter_forward_to_line_end(pEnd);
	//cap a huge single paragraph (e.g. minified one-liner) so the
	//pass stays bounded even when line snapping expands far
	const int nMaxChars = 262144;
	if(gtk_text_iter_get_offset(pEnd) - gtk_text_iter_get_offset(pStart) > nMaxChars){
		int nStart = nVisStart - 8192;
		if(nStart < gtk_text_iter_get_offset(pStart))
			nStart = gtk_text_iter_get_offset(pStart);
		int nEnd = nVisEnd + 8192;
		if(nEnd > gtk_text_iter_get_offset(pEnd))
			nEnd = gtk_text_iter_get_offset(pEnd);
		if(nEnd - nStart > nMaxChars)
			nEnd = nStart + nMaxChars;
		gtk_text_buffer_get_iter_at_offset(buffer, pStart, nStart);
		gtk_text_buffer_get_iter_at_offset(buffer, pEnd, nEnd);
		//do not split a word/token at the clamped edges
		for(int i = 0; i < 1000 && gtk_text_iter_get_offset(pStart) < nVisStart; i++){
			gunichar ch = gtk_text_iter_get_char(pStart);
			if(ch == ' ' || ch == '\t' || ch == '\n')
				break;
			if(!gtk_text_iter_forward_char(pStart))
				break;
		}
		for(int i = 0; i < 1000 && gtk_text_iter_get_offset(pEnd) > nVisEnd; i++){
			GtkTextIter itPrev = *pEnd;
			if(!gtk_text_iter_backward_char(&itPrev))
				break;
			gunichar ch = gtk_text_iter_get_char(&itPrev);
			if(ch == ' ' || ch == '\t' || ch == '\n')
				break;
			*pEnd = itPrev;
		}
	}
}

//connect scroll/resize so newly visible text gets processed
static void ConnectVisibleHandlers(GtkWidget *textview,
	void (*pfnScroll)(GtkAdjustment*, gpointer),
	void (*pfnSize)(GtkWidget*, GtkAllocation*, gpointer))
{
	GtkWidget *parent = gtk_widget_get_parent(textview);
	if(parent && GTK_IS_SCROLLED_WINDOW(parent)){
		GtkAdjustment *vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(parent));
		if(vadj)
			g_signal_connect(vadj, "value-changed", G_CALLBACK(pfnScroll), NULL);
	}
	g_signal_connect(textview, "size-allocate", G_CALLBACK(pfnSize), NULL);
}

static gboolean RecheckIdle(gpointer)
{
	g_nTimer = 0;
	if(!g_bEnabled || g_bCodeNode || !g_pDict || !g_pTextView)
		return FALSE;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(g_pTextView));
	//only the visible range (+ margin), not the whole node:
	//checking a large script node word by word made typing lag
	GtkTextIter start, end;
	GetVisibleRange(g_pTextView, &start, &end);
	//same range, unchanged buffer: marks from the last pass are
	//still valid, do not clear/reapply/recheck (layout settling
	//after a node switch fired this repeatedly)
	if(g_nCheckedGen == g_nBufferGen &&
	   g_nCheckedStart == gtk_text_iter_get_offset(&start) &&
	   g_nCheckedEnd == gtk_text_iter_get_offset(&end))
		return FALSE;
	int nBaseOffset = gtk_text_iter_get_offset(&start);
	gchar *szText = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
	if(!szText)
		return FALSE;
	std::string strText(szText);
	g_free(szText);

	//remove marks only from the processed range, marks elsewhere
	//(from earlier scrolling) stay
	ClearMarksRange(&start, &end);
	GtkTextTag *tag = GetSpellTag(buffer);
	std::vector<SpellWord> words = SpellSplitWords(strText);
	//byte offsets -> char offsets incrementally: words are in
	//order, so advance a cursor instead of rescanning the text
	//from the start for every misspelled word (quadratic when
	//most words are unknown, e.g. a script in a plain node)
	const char *pCursor = strText.c_str();
	int nCursorByte = 0;
	int nCursorChar = 0;
	for(size_t i = 0; i < words.size(); i++){
		const std::string& w = words[i].strWord;
		if(0 != g_enchant.dict_check(g_pDict, w.c_str(), (ssize_t)w.size())){
			nCursorChar += (int)g_utf8_pointer_to_offset(pCursor, strText.c_str() + words[i].nStart);
			pCursor = strText.c_str() + words[i].nStart;
			nCursorByte = words[i].nStart;
			int nCharStart = nBaseOffset + nCursorChar;
			int nWordChars = (int)g_utf8_pointer_to_offset(pCursor, strText.c_str() + words[i].nEnd);
			int nCharEnd = nCharStart + nWordChars;
			(void)nCursorByte;
			GtkTextIter itStart, itEnd;
			gtk_text_buffer_get_iter_at_offset(buffer, &itStart, nCharStart);
			gtk_text_buffer_get_iter_at_offset(buffer, &itEnd, nCharEnd);
			gtk_text_buffer_apply_tag(buffer, tag, &itStart, &itEnd);
		}
	}
	g_nCheckedGen = g_nBufferGen;
	g_nCheckedStart = gtk_text_iter_get_offset(&start);
	g_nCheckedEnd = gtk_text_iter_get_offset(&end);
	return FALSE;
}

static void ScheduleRecheck()
{
	if(g_nTimer)
		g_source_remove(g_nTimer);
	g_nTimer = g_timeout_add(400, RecheckIdle, NULL);	//debounce
}

static void OnBufferChanged(GtkTextBuffer*, gpointer)
{
	g_nBufferGen++;
	if(g_bEnabled && !g_bCodeNode)
		ScheduleRecheck();
}

//scrolling/resizing brings new text into view: check that range
static void OnScrollChanged(GtkAdjustment *adj, gpointer)
{
	if(!g_bEnabled || g_bCodeNode)
		return;
	gdouble dValue = adj->value;
	if(dValue == g_dLastScroll)
		return; //layout settling repeats the same value
	g_dLastScroll = dValue;
	ScheduleRecheck();
}

static void OnSizeAllocate(GtkWidget*, GtkAllocation *alloc, gpointer)
{
	if(!g_bEnabled || g_bCodeNode || !alloc)
		return;
	if(alloc->width == g_nLastAllocW && alloc->height == g_nLastAllocH)
		return;
	g_nLastAllocW = alloc->width;
	g_nLastAllocH = alloc->height;
	ScheduleRecheck();
}

void spellcheck_init(GtkWidget *textview)
{
	g_pTextView = textview;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(textview));
	g_signal_connect(buffer, "changed", G_CALLBACK(OnBufferChanged), NULL);
	ConnectVisibleHandlers(textview, OnScrollChanged, OnSizeAllocate);
}

//code node (bash/c): script words are not natural language, so
//spellchecking is skipped entirely and old marks are removed.
//Switching back to a plain node rechecks the visible range.
void spellcheck_set_code_node(bool bCodeNode)
{
	g_bCodeNode = bCodeNode;
	if(g_bCodeNode){
		if(g_nTimer){ g_source_remove(g_nTimer); g_nTimer = 0; }
		ClearMarks();
	}
	else if(g_bEnabled && g_pDict)
		ScheduleRecheck();
}

//system locale language, stripped of .UTF-8 / @modifier.
//Check LC_ALL, LC_MESSAGES and LANG in that order and use the
//first real language: an LC_ALL=C (or POSIX) left in the
//environment must not hide a LANG=fi_FI.UTF-8 behind it, or
//auto would fall straight through to the en_US fallback.
static std::string LocaleLanguage()
{
	static const char *aszVars[] = { "LC_ALL", "LC_MESSAGES", "LANG" };
	for(size_t i = 0; i < sizeof(aszVars) / sizeof(aszVars[0]); i++){
		const char *szLang = getenv(aszVars[i]);
		if(!szLang || !*szLang)
			continue;
		std::string strLocale = szLang;
		size_t nPos = strLocale.find_first_of(".@");
		if(nPos != std::string::npos)
			strLocale = strLocale.substr(0, nPos);
		if(strLocale.empty() || strLocale == "C" || strLocale == "POSIX")
			continue;
		return strLocale;
	}
	return "";
}

static void AddCandidate(std::vector<std::string>& lst,
	const std::string& strLang)
{
	if(!strLang.empty() &&
	   std::find(lst.begin(), lst.end(), strLang) == lst.end())
		lst.push_back(strLang);
}

//open a dictionary for the system locale, then en_US / en.
//strWanted gets the locale, strUsed the dictionary opened.
//
//The language part is requested directly: with
//LANG=fi_FI.UTF-8 this requests "fi", and the regional tag
//"fi_FI" is never probed or requested. Voikko installs plain
//"fi", and probing/requesting "fi_FI" first apparently
//spoiled the following "fi" attempt, so spellchecking fell
//back to English even with libenchant-2-voikko + voikko-fi
//installed. No broker_dict_exists() probing on this path
//either; broker_request_dict() returns NULL for a missing
//dictionary.
static bool OpenDictionary(std::string& strUsed, std::string& strWanted)
{
	if(!g_pBroker)
		g_pBroker = g_enchant.broker_init();
	if(!g_pBroker)
		return false;
	strWanted = LocaleLanguage();
	std::string strPart = strWanted.substr(0, strWanted.find('_'));

	std::vector<std::string> lstTry;
	AddCandidate(lstTry, strPart);
	AddCandidate(lstTry, "en_US");
	AddCandidate(lstTry, "en");

	for(size_t i = 0; i < lstTry.size(); i++){
		g_pDict = g_enchant.broker_request_dict(g_pBroker, lstTry[i].c_str());
		if(g_pDict){
			strUsed = lstTry[i];
			return true;
		}
	}
	g_pDict = NULL;
	return false;
}

bool spellcheck_set_enabled(bool bEnable)
{
	if(!bEnable){
		g_bEnabled = false;
		if(g_nTimer){ g_source_remove(g_nTimer); g_nTimer = 0; }
		ClearMarks();
		return true;
	}
	if(!LoadEnchant()){
		gtkMessageBox(_("Spellcheck: libenchant-2 not found. Install libenchant-2 and a dictionary, e.g. libenchant-2-voikko + voikko-fi for Finnish."));
		return false;
	}
	if(!g_pDict){
		std::string strUsed, strWanted;
		if(!OpenDictionary(strUsed, strWanted)){
			std::string strMsg = _("Spellcheck: no dictionary found");
			if(!strWanted.empty())
				strMsg += " (" + strWanted + ", en_US)";
			strMsg += _(". Install a dictionary, e.g. libenchant-2-voikko + voikko-fi for Finnish.");
			gtkMessageBox(strMsg.c_str());
			return false;
		}
		g_strLang = strUsed;
		//no warning when the language part of the locale was
		//opened (fi_FI locale -> "fi" dictionary is success,
		//not a fallback)
		std::string strPart = strWanted.substr(0, strWanted.find('_'));
		if(!strWanted.empty() && strUsed != strWanted &&
		   strUsed != strPart){
			std::string strMsg = _("Spellcheck: dictionary for ");
			strMsg += strWanted;
			strMsg += _(" not found, using ");
			strMsg += strUsed;
			strMsg += _(". Install libenchant-2-voikko + voikko-fi for a Finnish dictionary.");
			gtkMessageBox(strMsg.c_str());
		}
	}
	g_bEnabled = true;
	if(!g_bCodeNode)
		ScheduleRecheck();
	return true;
}

bool spellcheck_is_enabled()
{
	return g_bEnabled;
}

//suggestion click: replace word range stored in item data
struct ReplaceInfo
{
	int nStart;	//char offset
	int nEnd;
	std::string strWord;
};

static void OnSuggestionActivate(GtkMenuItem *item, gpointer user_data)
{
	ReplaceInfo *pInfo = (ReplaceInfo*)user_data;
	if(!pInfo || !g_pTextView)
		return;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(g_pTextView));
	GtkTextIter itStart, itEnd;
	gtk_text_buffer_get_iter_at_offset(buffer, &itStart, pInfo->nStart);
	gtk_text_buffer_get_iter_at_offset(buffer, &itEnd, pInfo->nEnd);
	gtk_text_buffer_begin_user_action(buffer);
	gtk_text_buffer_delete(buffer, &itStart, &itEnd);
	gtk_text_buffer_insert(buffer, &itStart, pInfo->strWord.c_str(), -1);
	gtk_text_buffer_end_user_action(buffer);
	(void)item;
}

static void FreeReplaceInfo(gpointer data, GClosure*)
{
	delete (ReplaceInfo*)data;
}

void spellcheck_populate_popup(GtkWidget *textview, GtkMenu *menu, int nOffset)
{
	if(!g_bEnabled || g_bCodeNode || !g_pDict)
		return;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(textview));
	//only the clicked line (words do not span lines): splitting
	//the whole node on right-click lagged in large nodes too
	GtkTextIter itClick, start, end;
	gtk_text_buffer_get_iter_at_offset(buffer, &itClick, nOffset);
	start = itClick;
	gtk_text_iter_set_line_offset(&start, 0);
	end = itClick;
	gtk_text_iter_forward_to_line_end(&end);
	int nBaseOffset = gtk_text_iter_get_offset(&start);
	gchar *szText = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
	if(!szText)
		return;
	std::string strText(szText);
	g_free(szText);

	//char offset -> byte offset, relative to line start
	const gchar *pByte = g_utf8_offset_to_pointer(strText.c_str(), nOffset - nBaseOffset);
	int nByteOffset = (int)(pByte - strText.c_str());

	std::vector<SpellWord> words = SpellSplitWords(strText);
	for(size_t i = 0; i < words.size(); i++){
		if(nByteOffset < words[i].nStart || nByteOffset > words[i].nEnd)
			continue;
		const std::string& w = words[i].strWord;
		if(0 == g_enchant.dict_check(g_pDict, w.c_str(), (ssize_t)w.size()))
			return;	//correctly spelled
		size_t nSugg = 0;
		char **lstSugg = g_enchant.dict_suggest(g_pDict, w.c_str(), (ssize_t)w.size(), &nSugg);
		if(!lstSugg || nSugg == 0){
			if(lstSugg) g_enchant.dict_free_string_list(g_pDict, lstSugg);
			return;
		}
		int nCharStart = nBaseOffset + (int)g_utf8_pointer_to_offset(strText.c_str(), strText.c_str() + words[i].nStart);
		int nCharEnd = nBaseOffset + (int)g_utf8_pointer_to_offset(strText.c_str(), strText.c_str() + words[i].nEnd);
		size_t nMax = nSugg > 8 ? 8 : nSugg;
		//separator + suggestions at top of menu
		GtkWidget *sep = gtk_separator_menu_item_new();
		gtk_widget_show(sep);
		gtk_menu_shell_prepend(GTK_MENU_SHELL(menu), sep);
		for(size_t j = nMax; j-- > 0; ){
			GtkWidget *item = gtk_menu_item_new_with_label(lstSugg[j]);
			gtk_widget_show(item);
			gtk_menu_shell_prepend(GTK_MENU_SHELL(menu), item);
			ReplaceInfo *pInfo = new ReplaceInfo;
			pInfo->nStart = nCharStart;
			pInfo->nEnd = nCharEnd;
			pInfo->strWord = lstSugg[j];
			g_signal_connect_data(item, "activate", G_CALLBACK(OnSuggestionActivate),
				pInfo, FreeReplaceInfo, (GConnectFlags)0);
		}
		g_enchant.dict_free_string_list(g_pDict, lstSugg);
		return;
	}
}

