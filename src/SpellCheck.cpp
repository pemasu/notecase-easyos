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
#include <algorithm>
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
static std::string g_strLang;		//dictionary tag in use (fi, en_US)
static std::string g_strSetting;	//"" = Auto, else selected tag
static std::string g_strDictSetting;	//setting g_pDict was opened for
static bool g_bEnabled = false;
static bool g_bCodeNode = false;
static guint g_nTimer = 0;
static guint g_nMsgTimer = 0;
static std::string g_strPendingMsg;

//show a notice from idle, never as a modal dialog inside menu
//activation or startup restore (a modal before the main window is
//mapped can stay hidden behind it and look like a freeze)
static gboolean ShowPendingMsgIdle(gpointer)
{
	g_nMsgTimer = 0;
	if(!g_strPendingMsg.empty()){
		std::string strMsg = g_strPendingMsg;
		g_strPendingMsg.clear();
		gtkMessageBox(strMsg.c_str());
	}
	return FALSE;
}

static void QueueMessage(const std::string& strMsg)
{
	if(g_strPendingMsg.empty())
		g_strPendingMsg = strMsg;
	else if(g_strPendingMsg.find(strMsg) == std::string::npos)
		g_strPendingMsg += "\n" + strMsg;
	if(!g_nMsgTimer)
		g_nMsgTimer = g_idle_add(ShowPendingMsgIdle, NULL);
}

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
	if(!g_bEnabled || !g_pDict || !g_pTextView || g_bCodeNode)
		return FALSE;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(g_pTextView));
	GtkTextIter start, end;
	gtk_text_buffer_get_bounds(buffer, &start, &end);
	gchar *szText = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
	if(!szText)
		return FALSE;
	std::string strText(szText);
	g_free(szText);
	if(strText.size() > 256 * 1024){
		ClearMarks();
		return FALSE;	//very large node: skip rather than lag
	}

	ClearMarks();
	GtkTextTag *tag = GetSpellTag(buffer);
	std::vector<SpellWord> words = SpellSplitWords(strText);
	//words are in increasing byte order: incremental byte->char
	//conversion (from-the-start conversion per misspelled word is
	//quadratic, worst on wrong-language/script text)
	int nLastByte = 0;
	int nLastChar = 0;
	for(size_t i = 0; i < words.size(); i++){
		const std::string& w = words[i].strWord;
		if(0 != enchant_dict_check(g_pDict, w.c_str(), (ssize_t)w.size())){
			if(words[i].nStart < nLastByte){ nLastByte = 0; nLastChar = 0; }
			int nCharStart = nLastChar + (int)g_utf8_pointer_to_offset(
				strText.c_str() + nLastByte, strText.c_str() + words[i].nStart);
			int nCharEnd = nCharStart + (int)g_utf8_pointer_to_offset(
				strText.c_str() + words[i].nStart, strText.c_str() + words[i].nEnd);
			nLastByte = words[i].nEnd;
			nLastChar = nCharEnd;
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
	if(g_bEnabled && !g_bCodeNode)
		ScheduleRecheck();
}

void spellcheck_set_source_language(const std::string& strLanguage)
{
	bool bCode = !strLanguage.empty();
	if(bCode == g_bCodeNode)
		return;
	g_bCodeNode = bCode;
	if(g_bCodeNode){
		if(g_nTimer){ g_source_remove(g_nTimer); g_nTimer = 0; }
		ClearMarks();
	}
	else if(g_bEnabled)
		ScheduleRecheck();
}

void spellcheck_init(GtkWidget *textview)
{
	g_pTextView = textview;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(textview));
	g_signal_connect(buffer, "changed", G_CALLBACK(OnBufferChanged), NULL);
}

//language part of a tag: fi_FI -> fi, en -> en
static std::string LangPart(const std::string& strTag)
{
	size_t nPos = strTag.find_first_of("_-");
	if(nPos == std::string::npos)
		return strTag;
	return strTag.substr(0, nPos);
}

//strip .UTF-8 / @modifier; C and POSIX mean "no language"
static std::string NormalizeLocale(const char *szLang)
{
	if(!szLang || !*szLang)
		return "";
	std::string strLocale = szLang;
	size_t nPos = strLocale.find_first_of(".@");
	if(nPos != std::string::npos)
		strLocale = strLocale.substr(0, nPos);
	if(strLocale == "C" || strLocale == "POSIX")
		return "";
	return strLocale;
}

//Auto language from the environment, in locale precedence order.
//LC_ALL=C must not hide a Finnish LANG, so C/POSIX values are skipped.
static std::string LocaleLanguage()
{
	const char *szVars[] = { "LC_ALL", "LC_MESSAGES", "LANG" };
	for(size_t i = 0; i < sizeof(szVars)/sizeof(szVars[0]); i++){
		std::string strLocale = NormalizeLocale(getenv(szVars[i]));
		if(!strLocale.empty())
			return strLocale;
	}
	return "";
}

static bool EnsureBroker()
{
	if(!g_pBroker)
		g_pBroker = enchant_broker_init();
	return g_pBroker != NULL;
}

static void DescribeDictCb(const char *szLangTag, const char *,
                           const char *, const char *, void *pData)
{
	if(szLangTag && *szLangTag)
		((std::vector<std::string>*)pData)->push_back(szLangTag);
}

//installed dictionary tags, duplicates (several providers) removed
static std::vector<std::string> InstalledTags()
{
	std::vector<std::string> lst;
	if(!EnsureBroker())
		return lst;
	enchant_broker_list_dicts(g_pBroker, DescribeDictCb, &lst);
	std::sort(lst.begin(), lst.end());
	lst.erase(std::unique(lst.begin(), lst.end()), lst.end());
	return lst;
}

static bool TagInstalled(const std::vector<std::string>& lst,
                         const std::string& strTag)
{
	return std::find(lst.begin(), lst.end(), strTag) != lst.end();
}

static void AddCandidate(std::vector<std::string>& lst,
                         const std::string& strTag)
{
	if(!strTag.empty() &&
	   std::find(lst.begin(), lst.end(), strTag) == lst.end())
		lst.push_back(strTag);
}

struct OpenResult
{
	EnchantDict *pDict;
	std::string strUsed;		//tag actually opened
	std::string strWanted;		//selected tag or locale tag
	bool bSelectedMissing;		//selected dictionary no longer exists
	OpenResult() : pDict(NULL), bSelectedMissing(false) {}
};

//Open a dictionary for a setting ("" = Auto).
//No enchant_broker_dict_exists probing: voikko installs only "fi",
//and probing "fi_FI" first can spoil the following "fi" request.
//The installed list decides instead: an exact tag is requested only
//when enchant lists it, otherwise the language part is requested
//directly (fi_FI -> fi, en_GB stays en_GB when installed).
static bool OpenDictionaryFor(const std::string& strSetting,
                              OpenResult& res)
{
	res = OpenResult();
	if(!EnsureBroker())
		return false;
	std::vector<std::string> lstInstalled = InstalledTags();

	std::vector<std::string> lstPrimary;	//selected / Auto candidates
	std::vector<std::string> lstFallback;	//Auto after a missing selection
	if(!strSetting.empty()){
		res.strWanted = strSetting;
		if(TagInstalled(lstInstalled, strSetting))
			AddCandidate(lstPrimary, strSetting);
		AddCandidate(lstPrimary, LangPart(strSetting));
		//fallback: Auto, then English
		std::string strLocale = LocaleLanguage();
		if(!strLocale.empty()){
			if(TagInstalled(lstInstalled, strLocale))
				AddCandidate(lstFallback, strLocale);
			AddCandidate(lstFallback, LangPart(strLocale));
		}
	}
	else{
		std::string strLocale = LocaleLanguage();
		res.strWanted = strLocale;
		if(!strLocale.empty()){
			if(TagInstalled(lstInstalled, strLocale))
				AddCandidate(lstPrimary, strLocale);
			AddCandidate(lstPrimary, LangPart(strLocale));
		}
	}
	AddCandidate(lstFallback, "en_US");
	AddCandidate(lstFallback, "en");

	for(size_t i = 0; i < lstPrimary.size(); i++){
		EnchantDict *pDict = enchant_broker_request_dict(
			g_pBroker, lstPrimary[i].c_str());
		if(pDict){
			res.pDict = pDict;
			res.strUsed = lstPrimary[i];
			return true;
		}
	}
	for(size_t i = 0; i < lstFallback.size(); i++){
		if(std::find(lstPrimary.begin(), lstPrimary.end(),
		             lstFallback[i]) != lstPrimary.end())
			continue;
		EnchantDict *pDict = enchant_broker_request_dict(
			g_pBroker, lstFallback[i].c_str());
		if(pDict){
			res.pDict = pDict;
			res.strUsed = lstFallback[i];
			res.bSelectedMissing = !strSetting.empty();
			return true;
		}
	}
	return false;
}

//warn only when the opened dictionary is a different language than
//wanted (fi_FI wanted, fi opened is fine and stays silent)
static void QueueFallbackWarning(const OpenResult& res)
{
	if(res.bSelectedMissing){
		std::string strMsg = _("Spellcheck: dictionary for ");
		strMsg += res.strWanted;
		strMsg += _(" not found, using Auto.");
		QueueMessage(strMsg);
	}
	else if(!res.strWanted.empty() &&
	        LangPart(res.strUsed) != LangPart(res.strWanted)){
		std::string strMsg = _("Spellcheck: dictionary for ");
		strMsg += res.strWanted;
		strMsg += _(" not found, using ");
		strMsg += res.strUsed;
		strMsg += _(". Install libenchant-2-voikko + voikko-fi for a Finnish dictionary.");
		QueueMessage(strMsg);
	}
}

static std::string LanguageName(const std::string& strLang)
{
	struct { const char *szCode; const char *szName; } lstNames[] = {
		{ "fi", "Finnish" }, { "en", "English" },
		{ "sv", "Swedish" }, { "de", "German" },
		{ "fr", "French" }, { "es", "Spanish" },
		{ "it", "Italian" }, { "nl", "Dutch" },
		{ "da", "Danish" }, { "nb", "Norwegian" },
		{ "nn", "Norwegian" }, { "no", "Norwegian" },
		{ "et", "Estonian" }, { "ru", "Russian" },
		{ "pl", "Polish" }, { "pt", "Portuguese" },
		{ "cs", "Czech" }, { "sk", "Slovak" },
		{ "hu", "Hungarian" }, { "el", "Greek" },
		{ "tr", "Turkish" }, { "uk", "Ukrainian" },
		{ "lt", "Lithuanian" }, { "lv", "Latvian" },
		{ "sl", "Slovenian" }, { "hr", "Croatian" },
		{ "bg", "Bulgarian" }, { "ro", "Romanian" },
		{ "ca", "Catalan" }, { "id", "Indonesian" },
		{ "ms", "Malay" }, { "vi", "Vietnamese" },
		{ "th", "Thai" }, { "ja", "Japanese" },
		{ "ko", "Korean" }, { "zh", "Chinese" },
		{ "ar", "Arabic" }, { "he", "Hebrew" },
		{ "fa", "Persian" }, { "hi", "Hindi" },
		{ "ga", "Irish" }, { "cy", "Welsh" },
		{ "is", "Icelandic" }, { "sr", "Serbian" },
		{ "mk", "Macedonian" }, { "sq", "Albanian" },
		{ "hy", "Armenian" }, { "ka", "Georgian" },
		{ "az", "Azerbaijani" }, { "kk", "Kazakh" },
		{ "uz", "Uzbek" }, { "mn", "Mongolian" },
		{ "ne", "Nepali" }, { "ta", "Tamil" },
		{ "te", "Telugu" }, { "ml", "Malayalam" },
		{ "bn", "Bengali" }, { "mr", "Marathi" },
		{ "gu", "Gujarati" }, { "pa", "Punjabi" },
		{ "kn", "Kannada" }, { "or", "Odia" },
		{ "as", "Assamese" }, { "si", "Sinhala" },
		{ "km", "Khmer" }, { "lo", "Lao" },
		{ "my", "Burmese" }, { "am", "Amharic" },
		{ "sw", "Swahili" }, { "af", "Afrikaans" },
		{ "eu", "Basque" }, { "gl", "Galician" },
		{ "la", "Latin" }, { "eo", "Esperanto" },
	};
	for(size_t i = 0; i < sizeof(lstNames)/sizeof(lstNames[0]); i++)
		if(strLang == lstNames[i].szCode)
			return lstNames[i].szName;
	return "";
}

static bool SpellLangLess(const SpellLanguage& a, const SpellLanguage& b)
{
	if(a.strLabel != b.strLabel)
		return a.strLabel < b.strLabel;
	return a.strTag < b.strTag;
}

std::vector<SpellLanguage> spellcheck_list_languages()
{
	std::vector<SpellLanguage> lst;
	std::vector<std::string> lstTags = InstalledTags();
	for(size_t i = 0; i < lstTags.size(); i++){
		SpellLanguage lang;
		lang.strTag = lstTags[i];
		std::string strName = LanguageName(LangPart(lstTags[i]));
		lang.strLabel = strName.empty() ? lstTags[i]
		                                : strName + " (" + lstTags[i] + ")";
		lst.push_back(lang);
	}
	std::sort(lst.begin(), lst.end(), SpellLangLess);
	return lst;
}

std::string spellcheck_get_language()
{
	return g_strSetting;
}

bool spellcheck_set_language(const std::string& strSetting,
                             std::string& strActualSetting)
{
	if(strSetting == g_strSetting && (!g_bEnabled || g_pDict)){
		strActualSetting = g_strSetting;
		return true;
	}
	if(!g_bEnabled){
		//store only; the dictionary is opened (and a missing
		//selection falls back to Auto with one notice) when
		//spellcheck is switched on. The installed list at startup
		//does not always include every provider yet (voikko's
		//"fi" has been missing from it), so it must not be used
		//to reject a stored selection here.
		if(!strSetting.empty()){
			std::vector<std::string> lstInstalled = InstalledTags();
			//canonicalize fi_FI -> fi when only fi is installed
			g_strSetting = (!TagInstalled(lstInstalled, strSetting) &&
			                TagInstalled(lstInstalled, LangPart(strSetting)))
				? LangPart(strSetting) : strSetting;
		}
		else
			g_strSetting = "";
		strActualSetting = g_strSetting;
		return true;
	}
	//enabled: open the new dictionary first, keep the old one on failure
	OpenResult res;
	if(!OpenDictionaryFor(strSetting, res)){
		std::string strMsg = _("Spellcheck: no dictionary found");
		if(!res.strWanted.empty())
			strMsg += " (" + res.strWanted + ", en_US)";
		strMsg += _(". Install libenchant-2-voikko + voikko-fi for a Finnish dictionary.");
		QueueMessage(strMsg);
		strActualSetting = g_strSetting;
		return false;
	}
	if(g_pDict)
		enchant_broker_free_dict(g_pBroker, g_pDict);
	g_pDict = res.pDict;
	g_strLang = res.strUsed;
	if(res.bSelectedMissing)
		g_strSetting = "";
	else if(strSetting.empty())
		g_strSetting = "";
	else
		g_strSetting = res.strUsed;	//canonical tag actually opened
	g_strDictSetting = g_strSetting;
	strActualSetting = g_strSetting;
	QueueFallbackWarning(res);
	ScheduleRecheck();	//recheck the visible node with the new language
	return true;
}

bool spellcheck_set_enabled(bool bEnable)
{
	if(!bEnable){
		g_bEnabled = false;
		if(g_nTimer){ g_source_remove(g_nTimer); g_nTimer = 0; }
		ClearMarks();
		return true;
	}
	if(!g_pDict || g_strDictSetting != g_strSetting){
		//first enable, or the language was changed while disabled:
		//open (again) for the current setting, keep the old
		//dictionary if opening fails
		OpenResult res;
		if(!OpenDictionaryFor(g_strSetting, res)){
			std::string strMsg = _("Spellcheck: no dictionary found");
			if(!res.strWanted.empty())
				strMsg += " (" + res.strWanted + ", en_US)";
			strMsg += _(". Install libenchant-2-voikko + voikko-fi for a Finnish dictionary.");
			QueueMessage(strMsg);
			return false;
		}
		if(g_pDict)
			enchant_broker_free_dict(g_pBroker, g_pDict);
		g_pDict = res.pDict;
		g_strLang = res.strUsed;
		if(res.bSelectedMissing)
			g_strSetting = "";
		else if(!g_strSetting.empty())
			g_strSetting = res.strUsed;
		g_strDictSetting = g_strSetting;
		QueueFallbackWarning(res);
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
	if(!g_bEnabled || !g_pDict || g_bCodeNode)
		return;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(textview));
	GtkTextIter start, end;
	gtk_text_buffer_get_bounds(buffer, &start, &end);
	gchar *szText = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
	if(!szText)
		return;
	std::string strText(szText);
	g_free(szText);
	if(strText.size() > 256 * 1024)
		return;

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
