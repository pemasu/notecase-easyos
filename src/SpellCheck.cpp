////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: spellchecking for the text editor (enchant, optional)
////////////////////////////////////////////////////////////////////////////

#include "SpellCheck.h"
#include <glib.h>
#include <cstdlib>
#include <cstring>
#ifdef HAVE_ENCHANT
#include <enchant.h>
#include "interface.h"
#include "support.h"
#endif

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

#ifdef HAVE_ENCHANT

static GtkWidget *g_pTextView = NULL;
static EnchantBroker *g_pBroker = NULL;
static EnchantDict *g_pDict = NULL;
static std::string g_strLang;
static bool g_bEnabled = false;
static guint g_nTimer = 0;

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

static void ClearMarks()
{
	if(!g_pTextView)
		return;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(g_pTextView));
	GtkTextIter start, end;
	gtk_text_buffer_get_bounds(buffer, &start, &end);
	gtk_text_buffer_remove_tag_by_name(buffer, "spellcheck-error", &start, &end);
}

static gboolean RecheckIdle(gpointer)
{
	g_nTimer = 0;
	if(!g_bEnabled || !g_pDict || !g_pTextView)
		return FALSE;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(g_pTextView));
	GtkTextIter start, end;
	gtk_text_buffer_get_bounds(buffer, &start, &end);
	gchar *szText = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
	if(!szText)
		return FALSE;
	std::string strText(szText);
	g_free(szText);

	ClearMarks();
	GtkTextTag *tag = GetSpellTag(buffer);
	std::vector<SpellWord> words = SpellSplitWords(strText);
	for(size_t i = 0; i < words.size(); i++){
		const std::string& w = words[i].strWord;
		if(0 != enchant_dict_check(g_pDict, w.c_str(), (ssize_t)w.size())){
			//byte offsets -> char offsets
			int nCharStart = (int)g_utf8_pointer_to_offset(strText.c_str(), strText.c_str() + words[i].nStart);
			int nCharEnd = (int)g_utf8_pointer_to_offset(strText.c_str(), strText.c_str() + words[i].nEnd);
			GtkTextIter itStart, itEnd;
			gtk_text_buffer_get_iter_at_offset(buffer, &itStart, nCharStart);
			gtk_text_buffer_get_iter_at_offset(buffer, &itEnd, nCharEnd);
			gtk_text_buffer_apply_tag(buffer, tag, &itStart, &itEnd);
		}
	}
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
	if(g_bEnabled)
		ScheduleRecheck();
}

void spellcheck_init(GtkWidget *textview)
{
	g_pTextView = textview;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(textview));
	g_signal_connect(buffer, "changed", G_CALLBACK(OnBufferChanged), NULL);
}

//try locale language, then language part, then en_US / en
static bool OpenDictionary(std::string& strUsed, std::string& strWanted)
{
	if(!g_pBroker)
		g_pBroker = enchant_broker_init();
	if(!g_pBroker)
		return false;
	const char *szLang = getenv("LC_ALL");
	if(!szLang || !*szLang) szLang = getenv("LANG");
	std::string strLocale = szLang ? szLang : "";
	//strip .UTF-8 / @modifier
	size_t nPos = strLocale.find_first_of(".@");
	if(nPos != std::string::npos)
		strLocale = strLocale.substr(0, nPos);
	strWanted = strLocale;

	std::vector<std::string> lstTry;
	if(!strLocale.empty() && strLocale != "C" && strLocale != "POSIX"){
		lstTry.push_back(strLocale);
		size_t nUnder = strLocale.find('_');
		if(nUnder != std::string::npos)
			lstTry.push_back(strLocale.substr(0, nUnder));
	}
	lstTry.push_back("en_US");
	lstTry.push_back("en");

	for(size_t i = 0; i < lstTry.size(); i++){
		if(enchant_broker_dict_exists(g_pBroker, lstTry[i].c_str())){
			g_pDict = enchant_broker_request_dict(g_pBroker, lstTry[i].c_str());
			if(g_pDict){
				strUsed = lstTry[i];
				return true;
			}
		}
	}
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
	if(!g_pDict){
		std::string strUsed, strWanted;
		if(!OpenDictionary(strUsed, strWanted)){
			std::string strMsg = _("Spellcheck: no dictionary found");
			if(!strWanted.empty())
				strMsg += " (" + strWanted + ", en_US)";
			strMsg += _(". Install a hunspell dictionary, e.g. hunspell-fi for Finnish.");
			gtkMessageBox(strMsg.c_str());
			return false;
		}
		g_strLang = strUsed;
		if(!strWanted.empty() && strUsed != strWanted &&
		   strUsed.compare(0, strWanted.size(), strWanted) != 0){
			std::string strMsg = _("Spellcheck: dictionary for ");
			strMsg += strWanted;
			strMsg += _(" not found, using ");
			strMsg += strUsed;
			strMsg += _(". Install hunspell-fi for a Finnish dictionary.");
			gtkMessageBox(strMsg.c_str());
		}
	}
	g_bEnabled = true;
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
	if(!g_bEnabled || !g_pDict)
		return;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(textview));
	GtkTextIter start, end;
	gtk_text_buffer_get_bounds(buffer, &start, &end);
	gchar *szText = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
	if(!szText)
		return;
	std::string strText(szText);
	g_free(szText);

	//char offset -> byte offset
	const gchar *pByte = g_utf8_offset_to_pointer(strText.c_str(), nOffset);
	int nByteOffset = (int)(pByte - strText.c_str());

	std::vector<SpellWord> words = SpellSplitWords(strText);
	for(size_t i = 0; i < words.size(); i++){
		if(nByteOffset < words[i].nStart || nByteOffset > words[i].nEnd)
			continue;
		const std::string& w = words[i].strWord;
		if(0 == enchant_dict_check(g_pDict, w.c_str(), (ssize_t)w.size()))
			return;	//correctly spelled
		size_t nSugg = 0;
		char **lstSugg = enchant_dict_suggest(g_pDict, w.c_str(), (ssize_t)w.size(), &nSugg);
		if(!lstSugg || nSugg == 0){
			if(lstSugg) enchant_dict_free_string_list(g_pDict, lstSugg);
			return;
		}
		int nCharStart = (int)g_utf8_pointer_to_offset(strText.c_str(), strText.c_str() + words[i].nStart);
		int nCharEnd = (int)g_utf8_pointer_to_offset(strText.c_str(), strText.c_str() + words[i].nEnd);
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
		enchant_dict_free_string_list(g_pDict, lstSugg);
		return;
	}
}

#endif // HAVE_ENCHANT
