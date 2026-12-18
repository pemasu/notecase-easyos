////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: Execute any file path or URL
////////////////////////////////////////////////////////////////////////////

#include <glib.h>
#include "../ExecuteFile.h"
#include "../config.h"
#include "../lib/debug.h"
#include <string>
#include <cstring>
#include <vector>
#include <algorithm>
#include <string.h>

 #include <map>
 static std::map<std::string, std::string> g_mapExt2Mime;
 static std::map<std::string, std::string> g_mapMime2Prog;
 static bool g_bMimeMapsLoaded = false;
 bool LoadMimeTypes(const char *szTypesFile, const char *szProgsFile);

void trim(std::string& str);
std::string GetFileExt(const char *);
bool Open(const std::string& path, const std::string& args);
std::string FileNameFromUTF8(const std::string& fileNameInUTF8);

bool ExecuteFile(const char *szFile, const char *szArgs, const char *szDir, void *nData)
{
	return Open(szFile, szArgs);
}

namespace Glib
{

template<typename T>
struct ListTraits
{
	typedef T CType;
	typedef T CppType;

	static CType ToCType(const CppType& value) { return value; }
	static CppType ToCppType(const CType& value) { return value; }
	static void ReleaseCType(const CType& ) {}
};

template<>
struct ListTraits<std::string>
{
	typedef char* CType;
	typedef std::string CppType;

	static CType ToCType(const CppType& value)
	{
		return static_cast<CType>(g_memdup(value.c_str(), value.size() + 1));
	}
	static CppType ToCppType(const CType& value)
	{
		return value;
	}
	static void ReleaseCType(const CType& value)
	{
		g_free(value);
	}
};

// GList wrapper.
// TODO: Consider using Glibmm instead of reimplementing wrappers.
template< typename T, typename Traits = ListTraits<T> >
class List
{
public:
	List() : m_handle(0) {}
	// transfers ownership
	List(const List& other) : m_handle(g_list_copy(other.m_handle))
	{
		other.m_handle = 0;
	}
	virtual ~List()
	{
		for (GList* node = m_handle; node != 0; node = node->next)
			Traits::ReleaseCType(static_cast<typename Traits::CType>(node->data));
		g_list_free(m_handle);
	}

	const List& operator=(const List& other)
	{
		List temp(other);
		Swap(temp);
		return *this;
	}

	void Swap(List& other)
	{
		std::swap(m_handle, other.m_handle);
	}

	GList* GetHandle() const
	{
		return m_handle;
	}

	void Append(const T& t)
	{
		m_handle = g_list_append(m_handle, Traits::ToCType(t));
	}

private:
	mutable GList* m_handle;
};

} // namespace Glib

std::string FileNameFromUTF8(const std::string& fileNameInUTF8)
{
	std::string fileName;
	gsize bytesWritten = 0;

	// On Windows GLib uses UTF-8 for filenames, but as well as we operate
	// on native Windows API, conversion to the encoding used in current
	// locale is required.

#if defined(G_OS_WIN32)
	gchar *pFileName = g_locale_from_utf8(fileNameInUTF8.c_str(), -1, 0, &bytesWritten, 0);
#else
	gchar *pFileName = g_filename_from_utf8(fileNameInUTF8.c_str(), -1, 0, &bytesWritten, 0);
#endif

	if (!pFileName)
	{
		// In case of error leave the string intact and hope for the best.
		fileName = fileNameInUTF8;
	}
	else{
		fileName = pFileName;
		g_free(pFileName);
	}

	return fileName;
}


bool Execute(const std::string& path, const std::string& args, const std::string& dir)
{
	const char* const pathStr = path.c_str();
	std::vector<char> pathBuffer(pathStr, pathStr + path.size() + 1);

	const char* const argsStr = args.c_str();
	std::vector<char> argsBuffer(argsStr, argsStr + args.size() + 1);

	// TODO: support more than one argument
	std::vector<char*> argv;
	argv.push_back(&pathBuffer[0]);
	if (!args.empty())
		argv.push_back(&argsBuffer[0]);
	argv.push_back(0);

	return g_spawn_async(dir.c_str(), &argv[0], 0, G_SPAWN_SEARCH_PATH, 0, 0, 0, 0);
}

// ---------------------------------------------------------------------------
// Opening a file or URL with an external program.
//
// The old implementation relied only on /etc/mime.types + /etc/mailcap and,
// when no handler was found there, tried to execute the file itself.  On
// EasyOS that worked for .txt (mailcap has a text/plain handler) but not
// for .pdf (no application/pdf handler in mailcap), so double-clicking a
// PDF attachment silently did nothing.
//
// Now a list of opener attempts is built and tried in order.  Each attempt
// is spawned without a shell (argv form, so paths with spaces or quotes are
// safe).  If an opener exits with an error shortly after starting, the next
// attempt is tried; an opener that stays running (browser, viewer) is left
// alone.  Only programs that actually exist on this system are attempted.
// ---------------------------------------------------------------------------

typedef std::vector<std::string> Argv;

struct OpenAttempts
{
	std::vector<Argv> lstAttempts;
	size_t nIdx;
	gint64 nStartUsec;
	OpenAttempts() : nIdx(0), nStartUsec(0) {}
};

static std::string ResolveProgram(const std::string& strProg)
{
	if(strProg.empty())
		return "";
	if(strProg.find('/') != std::string::npos)
		return g_file_test(strProg.c_str(), G_FILE_TEST_IS_EXECUTABLE) ? strProg : "";
	gchar *szPath = g_find_program_in_path(strProg.c_str());
	if(!szPath)
		return "";
	std::string strPath = szPath;
	g_free(szPath);
	return strPath;
}

static void AddAttempt(std::vector<Argv>& lst, const Argv& argv)
{
	if(argv.empty() || argv[0].empty())
		return;
	for(size_t i = 0; i < lst.size(); i++)
		if(lst[i] == argv)
			return;	// already in the list
	lst.push_back(argv);
}

// Attempt: <prog> <arg>   (arg may be empty for no argument)
static void AddProgramAttempt(std::vector<Argv>& lst, const char *szProg, const std::string& strArg)
{
	std::string strProg = ResolveProgram(szProg);
	if(strProg.empty())
		return;
	Argv argv;
	argv.push_back(strProg);
	if(!strArg.empty())
		argv.push_back(strArg);
	AddAttempt(lst, argv);
}

// Attempt from a mailcap command template, e.g. "evince %s".
// The path is shell-quoted before substitution and the result parsed back
// into argv form, so no shell ever sees the path.  (The old code used
// sprintf into a fixed 2048-byte buffer with the path unquoted.)
static void AddCommandAttempt(std::vector<Argv>& lst, const std::string& strTemplate, const std::string& strPath)
{
	if(strTemplate.empty())
		return;

	// Templates often quote the placeholder themselves (less '%s',
	// editor "%s").  We shell-quote the path before substitution, so
	// remove the template's own quotes first: "%s" would otherwise
	// become "'/tmp/x.txt'" and the editor would open an empty file
	// whose name literally contains the single quotes.
	std::string strTpl = strTemplate;
	for(size_t i = 0; i + 3 < strTpl.size(); )
	{
		if((strTpl[i] == '\'' || strTpl[i] == '"') &&
		   strTpl[i+1] == '%' && strTpl[i+2] == 's' &&
		   strTpl[i+3] == strTpl[i])
		{
			strTpl.erase(i+3, 1);
			strTpl.erase(i, 1);
		}
		else
			i++;
	}

	gchar *szQuoted = g_shell_quote(strPath.c_str());
	std::string strCmd;
	bool bSubstituted = false;
	for(size_t i = 0; i < strTpl.size(); i++)
	{
		if(strTpl[i] == '%' && i + 1 < strTpl.size())
		{
			if(strTpl[i+1] == 's')
			{
				strCmd += szQuoted;
				bSubstituted = true;
				i++;
				continue;
			}
			if(strTpl[i+1] == '%')
			{
				strCmd += '%';
				i++;
				continue;
			}
		}
		strCmd += strTpl[i];
	}
	if(!bSubstituted)
	{
		strCmd += ' ';
		strCmd += szQuoted;
	}
	g_free(szQuoted);

	gint nArgc = 0;
	gchar **pArgv = NULL;
	GError *pError = NULL;
	if(!g_shell_parse_argv(strCmd.c_str(), &nArgc, &pArgv, &pError) || nArgc < 1)
	{
		if(pError) g_error_free(pError);
		if(pArgv) g_strfreev(pArgv);
		return;
	}

	std::string strProg = ResolveProgram(pArgv[0]);
	if(strProg.empty())
	{
		TRACE("Mailcap handler not installed: %s\n", pArgv[0]);
		g_strfreev(pArgv);
		return;
	}

	Argv argv;
	argv.push_back(strProg);
	for(gint i = 1; i < nArgc; i++)
		argv.push_back(pArgv[i]);
	g_strfreev(pArgv);
	AddAttempt(lst, argv);
}

static std::string GetMailcapProg(const std::string& strMime)
{
	if(strMime.empty())
		return "";
	std::map<std::string, std::string>::const_iterator it = g_mapMime2Prog.find(strMime);
	if(it != g_mapMime2Prog.end() && !it->second.empty())
		return it->second;
	// image/jpeg -> image/*
	std::string::size_type nPos = strMime.find('/');
	if(nPos != std::string::npos)
	{
		it = g_mapMime2Prog.find(strMime.substr(0, nPos+1) + "*");
		if(it != g_mapMime2Prog.end() && !it->second.empty())
			return it->second;
	}
	it = g_mapMime2Prog.find("*/*");
	if(it != g_mapMime2Prog.end())
		return it->second;
	return "";
}

static bool SpawnNextAttempt(OpenAttempts *pAttempts);

static void OnOpenerExited(GPid pid, gint nStatus, gpointer pData)
{
	OpenAttempts *pAttempts = (OpenAttempts *)pData;
	g_spawn_close_pid(pid);

	bool bOk = g_spawn_check_wait_status(nStatus, NULL);
	gint64 nElapsedUsec = g_get_monotonic_time() - pAttempts->nStartUsec;

	// A quick failure means this opener could not handle the file
	// (e.g. xdg-open found no handler): try the next one.  A program
	// that ran for a while was a real viewer/browser session, so its
	// exit status must not pop up another opener afterwards.
	if(!bOk && nElapsedUsec < 5 * G_USEC_PER_SEC &&
	   pAttempts->nIdx + 1 < pAttempts->lstAttempts.size())
	{
		TRACE("Opener failed, trying next one\n");
		pAttempts->nIdx++;
		if(SpawnNextAttempt(pAttempts))
			return;
	}
	delete pAttempts;
}

static bool SpawnNextAttempt(OpenAttempts *pAttempts)
{
	while(pAttempts->nIdx < pAttempts->lstAttempts.size())
	{
		const Argv& argv = pAttempts->lstAttempts[pAttempts->nIdx];
		std::vector<char*> pArgv;
		for(size_t i = 0; i < argv.size(); i++)
			pArgv.push_back(const_cast<char*>(argv[i].c_str()));
		pArgv.push_back(NULL);

		TRACE("Open attempt: %s %s\n", argv[0].c_str(),
		      argv.size() > 1 ? argv[1].c_str() : "");

		GPid pid = 0;
		GError *pError = NULL;
		if(g_spawn_async(NULL, &pArgv[0], NULL,
		                 (GSpawnFlags)(G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD),
		                 NULL, NULL, &pid, &pError))
		{
			pAttempts->nStartUsec = g_get_monotonic_time();
			g_child_watch_add(pid, OnOpenerExited, pAttempts);
			return true;
		}
		TRACE("Spawn failed: %s\n", pError ? pError->message : "?");
		if(pError) g_error_free(pError);
		pAttempts->nIdx++;
	}
	delete pAttempts;
	return false;
}

static std::string ToLower(const std::string& str)
{
	std::string strLower = str;
	for(size_t i = 0; i < strLower.size(); i++)
		strLower[i] = g_ascii_tolower(strLower[i]);
	return strLower;
}

static bool ExtIn(const std::string& strExt, const char *szList)
{
	// szList: space-separated extensions, e.g. "png jpg gif"
	std::string strList = std::string(" ") + szList + " ";
	return strList.find(" " + strExt + " ") != std::string::npos;
}

bool Open(const std::string& path, const std::string& args)
{
	(void)args;	// historically ignored

	if(!g_bMimeMapsLoaded){
		LoadMimeTypes("/etc/mime.types", "/etc/mailcap");
		g_bMimeMapsLoaded = true;
	}

	const bool bHttp   = path.substr(0, 7) == "http://" ||
	                     path.substr(0, 8) == "https://" ||
	                     path.substr(0, 6) == "ftp://";
	const bool bMailto = path.substr(0, 7) == "mailto:";

	std::string strExt;
	if(!bHttp && !bMailto)
	{
		strExt = GetFileExt(path.c_str());
		if(!strExt.empty() && strExt[0] == '.')
			strExt = strExt.substr(1);
		strExt = ToLower(strExt);
	}

	std::string strMime;
	if(bHttp)
		strMime = "text/html";
	else if(bMailto)
		strMime = "message/rfc822";
	else if(!strExt.empty())
	{
		std::map<std::string, std::string>::const_iterator it = g_mapExt2Mime.find(strExt);
		if(it != g_mapExt2Mime.end())
			strMime = it->second;
	}
	TRACE("Open: %s ext=%s mime=%s\n", path.c_str(), strExt.c_str(), strMime.c_str());

	// Browsers are happiest with a file:// URI for a local file.
	std::string strFileUri = path;
	if(!bHttp && !bMailto && !path.empty() && path[0] == '/')
	{
		gchar *szUri = g_filename_to_uri(path.c_str(), NULL, NULL);
		if(szUri)
		{
			strFileUri = szUri;
			g_free(szUri);
		}
	}

	std::vector<Argv> lst;
	const std::string strMailcapProg = GetMailcapProg(strMime);

	if(strExt == "pdf" || strMime == "application/pdf")
	{
		// A real PDF viewer first (whichever is installed), then the
		// system opener, then mailcap, and finally the browser, which
		// can always display a PDF on EasyOS.
		static const char *szViewers[] = {
			"defaultpdfviewer", "evince", "epdfview", "atril", "okular",
			"qpdfview", "zathura", "mupdf", "xpdf", NULL
		};
		for(int i = 0; szViewers[i]; i++)
			AddProgramAttempt(lst, szViewers[i], path);
		AddProgramAttempt(lst, "xdg-open", path);
		{
			Argv argv;
			std::string strGio = ResolveProgram("gio");
			if(!strGio.empty())
			{
				argv.push_back(strGio);
				argv.push_back("open");
				argv.push_back(path);
				AddAttempt(lst, argv);
			}
		}
		AddCommandAttempt(lst, strMailcapProg, path);
		AddProgramAttempt(lst, "defaultbrowser", strFileUri);
		AddProgramAttempt(lst, "chromium", strFileUri);
		AddProgramAttempt(lst, "google-chrome", strFileUri);
		AddProgramAttempt(lst, "firefox", strFileUri);
	}
	else if(bHttp)
	{
		AddProgramAttempt(lst, "defaultbrowser", path);
		AddProgramAttempt(lst, "xdg-open", path);
		AddCommandAttempt(lst, strMailcapProg, path);
		AddProgramAttempt(lst, "chromium", path);
		AddProgramAttempt(lst, "google-chrome", path);
		AddProgramAttempt(lst, "firefox", path);
	}
	else if(bMailto)
	{
		AddProgramAttempt(lst, "defaultemail", path);
		AddProgramAttempt(lst, "xdg-open", path);
		AddCommandAttempt(lst, strMailcapProg, path);
	}
	else if(ExtIn(strExt, "txt log md text patch diff sh bash c h cpp cxx py pl rb js ini cfg conf"))
	{
		// Text first with a real editor.  The first mailcap
		// text/plain entry is often a pager (less/more with
		// needsterminal) or a quoted template, which opened an
		// empty editor for .txt attachments; mailcap is only a
		// later fallback here.
		AddProgramAttempt(lst, "defaulttexteditor", path);
		AddProgramAttempt(lst, "geany", path);
		AddProgramAttempt(lst, "xdg-open", path);
		{
			Argv argv;
			std::string strGio = ResolveProgram("gio");
			if(!strGio.empty())
			{
				argv.push_back(strGio);
				argv.push_back("open");
				argv.push_back(path);
				AddAttempt(lst, argv);
			}
		}
		AddCommandAttempt(lst, strMailcapProg, path);
	}
	else
	{
		AddCommandAttempt(lst, strMailcapProg, path);
		AddProgramAttempt(lst, "xdg-open", path);
		{
			Argv argv;
			std::string strGio = ResolveProgram("gio");
			if(!strGio.empty())
			{
				argv.push_back(strGio);
				argv.push_back("open");
				argv.push_back(path);
				AddAttempt(lst, argv);
			}
		}

		if(ExtIn(strExt, "htm html xhtml"))
		{
			AddProgramAttempt(lst, "defaultbrowser", strFileUri);
			AddProgramAttempt(lst, "chromium", strFileUri);
			AddProgramAttempt(lst, "firefox", strFileUri);
		}
		else if(ExtIn(strExt, "png jpg jpeg gif bmp xpm svg webp tif tiff"))
		{
			AddProgramAttempt(lst, "defaultimageviewer", path);
			AddProgramAttempt(lst, "eog", path);
			AddProgramAttempt(lst, "mirage", path);
			AddProgramAttempt(lst, "gpicview", path);
		}
		else if(ExtIn(strExt, "mp3 wav ogg flac mp4 mkv avi mov webm"))
		{
			AddProgramAttempt(lst, "defaultmediaplayer", path);
			AddProgramAttempt(lst, "mpv", path);
			AddProgramAttempt(lst, "vlc", path);
		}
		else if(ExtIn(strExt, "doc docx odt rtf"))
		{
			AddProgramAttempt(lst, "defaultwordprocessor", path);
			AddProgramAttempt(lst, "abiword", path);
			AddProgramAttempt(lst, "libreoffice", path);
		}
		else if(ExtIn(strExt, "xls xlsx ods csv"))
		{
			AddProgramAttempt(lst, "defaultspreadsheet", path);
			AddProgramAttempt(lst, "gnumeric", path);
			AddProgramAttempt(lst, "libreoffice", path);
		}
		else if(ExtIn(strExt, "zip tar gz bz2 xz 7z rar"))
		{
			AddProgramAttempt(lst, "xarchiver", path);
			AddProgramAttempt(lst, "file-roller", path);
			AddProgramAttempt(lst, "ark", path);
		}
	}

	if(lst.empty() && !bHttp && !bMailto &&
	   g_file_test(path.c_str(), G_FILE_TEST_IS_EXECUTABLE))
	{
		// Last resort, as before: run the file itself (a script).
		Argv argv;
		argv.push_back(path);
		AddAttempt(lst, argv);
	}

	if(lst.empty())
	{
		TRACE("No opener found for %s\n", path.c_str());
		return false;
	}

	OpenAttempts *pAttempts = new OpenAttempts;
	pAttempts->lstAttempts = lst;
	return SpawnNextAttempt(pAttempts);
}

bool LoadMimeTypes(const char *szTypesFile, const char *szProgsFile)
{
	// Load MIME types.  Lines are whitespace-separated (tabs and/or
	// spaces): "application/pdf pdf" or "text/plain txt text".
	// The old parser required a tab, so entries written with spaces
	// were silently missed.
	FILE *pTFile = fopen(szTypesFile, "r");
	if(pTFile)
	{
		char szBuffer[4096];
		while(NULL != fgets(szBuffer, sizeof(szBuffer), pTFile))
		{
			std::string strLine = szBuffer;
			trim(strLine);
			if(strLine.empty() || strLine[0] == '#')
				continue;

			// split into whitespace-separated tokens
			std::vector<std::string> lstTokens;
			std::string::size_type nPos = 0;
			while(nPos < strLine.size())
			{
				while(nPos < strLine.size() &&
				      (strLine[nPos] == ' ' || strLine[nPos] == '\t'))
					nPos++;
				std::string::size_type nEnd = nPos;
				while(nEnd < strLine.size() &&
				      strLine[nEnd] != ' ' && strLine[nEnd] != '\t')
					nEnd++;
				if(nEnd > nPos)
					lstTokens.push_back(strLine.substr(nPos, nEnd - nPos));
				nPos = nEnd;
			}

			if(lstTokens.size() >= 2 &&
			   lstTokens[0].find('/') != std::string::npos)
			{
				for(size_t i = 1; i < lstTokens.size(); i++)
				{
					std::string strExt = ToLower(lstTokens[i]);
					// first mapping wins, later duplicates in
					// mime.types must not steal the extension
					if(g_mapExt2Mime.find(strExt) == g_mapExt2Mime.end())
						g_mapExt2Mime[strExt] = lstTokens[0];
				}
			}
		}
		fclose(pTFile);
	}

	// Load MIME handler programs from mailcap:
	// "application/pdf; evince %s; description=..."
	// The separator may be ";" with or without a following space, and
	// the first entry for a type wins (mailcap order is preference).
	FILE *pPFile = fopen(szProgsFile, "r");
	if(pPFile)
	{
		char szBuffer[4096];
		std::string strPending;
		while(NULL != fgets(szBuffer, sizeof(szBuffer), pPFile))
		{
			std::string strLine = strPending + szBuffer;
			strPending = "";
			// mailcap lines may continue with a trailing backslash
			std::string strTrimmed = strLine;
			trim(strTrimmed);
			if(!strTrimmed.empty() &&
			   strTrimmed[strTrimmed.size()-1] == '\\')
			{
				strPending = strTrimmed.substr(0, strTrimmed.size()-1);
				continue;
			}
			trim(strLine);
			if(strLine.empty() || strLine[0] == '#')
				continue;

			std::string::size_type nPos = strLine.find(';');
			if(nPos == std::string::npos)
				continue;

			std::string strMime = strLine.substr(0, nPos);
			trim(strMime);
			std::string strRest = strLine.substr(nPos + 1);
			nPos = strRest.find(';');
			std::string strProg = (nPos == std::string::npos)
				? strRest : strRest.substr(0, nPos);
			trim(strProg);

			// Skip handlers that need a terminal or just dump to
			// stdout (less/more/cat for text/plain): spawned
			// without a tty they show nothing and exit 0, so the
			// next opener would never be tried.  The first usable
			// entry for a type wins.
			std::string strFlags = ToLower(strLine);
			bool bUnusable =
				strFlags.find("needsterminal") != std::string::npos ||
				strFlags.find("copiousoutput") != std::string::npos;
			if(!bUnusable && !strMime.empty() && !strProg.empty() &&
			   g_mapMime2Prog.find(strMime) == g_mapMime2Prog.end())
				g_mapMime2Prog[strMime] = strProg;
		}
		fclose(pPFile);
	}

	return true;
}

void trim(std::string& str)
{
	std::string::size_type pos = str.find_last_not_of(" \t\r\n");
	if(pos != std::string::npos)
	{
		str.erase(pos + 1);
		pos = str.find_first_not_of(" \t\r\n");
		if(pos != std::string::npos)
			str.erase(0, pos);
	}
	else
		str.erase(str.begin(), str.end());
}
