////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: Implements OPML format I/O (reading and writing)
////////////////////////////////////////////////////////////////////////////

#include "FormatIOOpml.h"
#include "DocumentIterator.h"
#include "debug.h"
#include <stdio.h>	//fopen
#include <string.h>	//strcasecmp
#include <glib.h>	//g_convert for non-UTF-8 input
#include <string>
#include <vector>

// depth of node (root level = 0), counted through parent chain
static int NodeDepth(NoteDocument &doc, int nIdx)
{
	int nDepth = 0;
	int nPID = doc.GetNodeByIdx(nIdx).m_nParentID;
	while(nPID >= 0)
	{
		nDepth++;
		int nParentIdx = doc.GetIdxFromID(nPID);
		if(nParentIdx < 0)
			break;
		nPID = doc.GetNodeByIdx(nParentIdx).m_nParentID;
	}
	return nDepth;
}

// escape text for use inside an XML attribute value
static std::string EscapeXmlAttr(const std::string &strText)
{
	std::string strOut;
	for(size_t i=0; i<strText.size(); i++)
	{
		unsigned char c = (unsigned char)strText[i];
		switch(c)
		{
			case '&': strOut += "&amp;"; break;
			case '<': strOut += "&lt;"; break;
			case '>': strOut += "&gt;"; break;
			case '"': strOut += "&quot;"; break;
			case '\n': strOut += "&#10;"; break;
			case '\r': strOut += "&#13;"; break;
			case '\t': strOut += "&#9;"; break;
			default:
				if(c >= 0x20)
					strOut += (char)c;
				break;
		}
	}
	return strOut;
}

// === BEGIN pure parser (test harness) ===
// Everything between the BEGIN/END markers depends only on the
// standard library, so it can be extracted and unit tested as is.

struct OpmlElem
{
	std::string strName;
	int nOutlineIdx;	//index into node list, -1 if not an outline
};

struct OpmlNode
{
	int nDepth;
	std::string strTitle;
	std::string strText;
	std::string strContent;	//element text content, merged at the end
	OpmlNode() : nDepth(0) {}
};

static bool OpmlIsValidUtf8(const std::string &str)
{
	size_t i = 0;
	while(i < str.size())
	{
		unsigned char c = (unsigned char)str[i];
		if(c < 0x80)
		{
			i++;
			continue;
		}
		int nLen;
		unsigned int nCode;
		if((c & 0xE0) == 0xC0)      { nLen = 2; nCode = c & 0x1F; }
		else if((c & 0xF0) == 0xE0) { nLen = 3; nCode = c & 0x0F; }
		else if((c & 0xF8) == 0xF0) { nLen = 4; nCode = c & 0x07; }
		else
			return false;
		if(i + nLen > str.size())
			return false;
		for(int j=1; j<nLen; j++)
		{
			unsigned char cc = (unsigned char)str[i+j];
			if((cc & 0xC0) != 0x80)
				return false;
			nCode = (nCode << 6) | (cc & 0x3F);
		}
		if( (2 == nLen && nCode < 0x80) ||
			(3 == nLen && nCode < 0x800) ||
			(4 == nLen && nCode < 0x10000) ||
			nCode > 0x10FFFF ||
			(nCode >= 0xD800 && nCode <= 0xDFFF) )
			return false;
		i += nLen;
	}
	return true;
}

static void OpmlAppendUtf8(std::string &strOut, unsigned int nCode)
{
	if(nCode < 0x80)
		strOut += (char)nCode;
	else if(nCode < 0x800)
	{
		strOut += (char)(0xC0 | (nCode >> 6));
		strOut += (char)(0x80 | (nCode & 0x3F));
	}
	else if(nCode < 0x10000)
	{
		strOut += (char)(0xE0 | (nCode >> 12));
		strOut += (char)(0x80 | ((nCode >> 6) & 0x3F));
		strOut += (char)(0x80 | (nCode & 0x3F));
	}
	else
	{
		strOut += (char)(0xF0 | (nCode >> 18));
		strOut += (char)(0x80 | ((nCode >> 12) & 0x3F));
		strOut += (char)(0x80 | ((nCode >> 6) & 0x3F));
		strOut += (char)(0x80 | (nCode & 0x3F));
	}
}

//Decode XML entities. When bAttr is true, literal tab/newline
//characters become spaces (XML attribute normalization), while
//entity forms like &#10; are preserved. Returns false on an
//unknown or malformed entity.
static bool OpmlDecodeEntities(const std::string &strIn, std::string &strOut, bool bAttr)
{
	strOut.clear();
	for(size_t i=0; i<strIn.size(); i++)
	{
		char c = strIn[i];
		if('&' != c)
		{
			if(bAttr && ('\t' == c || '\n' == c || '\r' == c))
				strOut += ' ';
			else
				strOut += c;
			continue;
		}
		size_t nSemi = strIn.find(';', i);
		if(nSemi == std::string::npos || nSemi - i > 12)
			return false;
		std::string strEnt = strIn.substr(i + 1, nSemi - i - 1);
		if(strEnt == "amp")       strOut += '&';
		else if(strEnt == "lt")   strOut += '<';
		else if(strEnt == "gt")   strOut += '>';
		else if(strEnt == "quot") strOut += '"';
		else if(strEnt == "apos") strOut += '\'';
		else if(strEnt.size() > 1 && '#' == strEnt[0])
		{
			unsigned int nCode = 0;
			size_t j = 1;
			bool bHex = (strEnt.size() > 2 && ('x' == strEnt[1] || 'X' == strEnt[1]));
			if(bHex)
				j = 2;
			if(j >= strEnt.size())
				return false;
			for(; j<strEnt.size(); j++)
			{
				char d = strEnt[j];
				unsigned int nDigit;
				if(d >= '0' && d <= '9')      nDigit = d - '0';
				else if(bHex && d >= 'a' && d <= 'f') nDigit = d - 'a' + 10;
				else if(bHex && d >= 'A' && d <= 'F') nDigit = d - 'A' + 10;
				else
					return false;
				nCode = nCode * (bHex ? 16 : 10) + nDigit;
				if(nCode > 0x10FFFF)
					return false;
			}
			//only characters allowed in XML 1.0
			if( !(0x9 == nCode || 0xA == nCode || 0xD == nCode ||
				  (nCode >= 0x20 && nCode <= 0xD7FF) ||
				  (nCode >= 0xE000 && nCode <= 0xFFFD) ||
				  (nCode >= 0x10000 && nCode <= 0x10FFFF)) )
				return false;
			OpmlAppendUtf8(strOut, nCode);
		}
		else
			return false;
		i = nSemi;
	}
	return true;
}

static std::string OpmlTrim(const std::string &str)
{
	size_t nBegin = 0;
	while(nBegin < str.size() &&
		  (' ' == str[nBegin] || '\t' == str[nBegin] ||
		   '\n' == str[nBegin] || '\r' == str[nBegin]))
		nBegin++;
	size_t nEnd = str.size();
	while(nEnd > nBegin &&
		  (' ' == str[nEnd-1] || '\t' == str[nEnd-1] ||
		   '\n' == str[nEnd-1] || '\r' == str[nEnd-1]))
		nEnd--;
	return str.substr(nBegin, nEnd - nBegin);
}

static bool OpmlIsNameChar(char c, bool bFirst)
{
	if( (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
		'_' == c || (unsigned char)c >= 0x80 )
		return true;
	if(bFirst)
		return false;
	return (c >= '0' && c <= '9') || '-' == c || '.' == c || ':' == c;
}

//Parse OPML into a flat node list in document order.
//<outline text="title" _note="text"> nesting defines the tree;
//"title"/"note" attributes and element text content are accepted
//as fallbacks. Input must be UTF-8. Returns false on malformed
//XML, a non-OPML root element, or no outlines at all.
static bool ParseOpml(const std::string &strContent, std::vector<OpmlNode> &lstNodes)
{
	lstNodes.clear();
	std::string str = strContent;

	if(str.size() >= 3 &&
	   (unsigned char)str[0] == 0xEF &&
	   (unsigned char)str[1] == 0xBB &&
	   (unsigned char)str[2] == 0xBF)
		str.erase(0, 3);

	if(!OpmlIsValidUtf8(str))
		return false;

	std::vector<OpmlElem> lstStack;
	bool bRootSeen = false;
	bool bRootClosed = false;

	size_t nPos = 0;
	while(nPos < str.size())
	{
		if('<' != str[nPos])
		{
			//text content up to the next tag
			size_t nEnd = str.find('<', nPos);
			if(nEnd == std::string::npos)
				nEnd = str.size();
			std::string strRaw = str.substr(nPos, nEnd - nPos);
			//XML line ending normalization
			std::string strNorm;
			for(size_t i=0; i<strRaw.size(); i++)
			{
				if('\r' == strRaw[i])
				{
					strNorm += '\n';
					if(i + 1 < strRaw.size() && '\n' == strRaw[i+1])
						i++;
				}
				else
					strNorm += strRaw[i];
			}
			std::string strText;
			if(!OpmlDecodeEntities(strNorm, strText, false))
				return false;
			if(!OpmlTrim(strText).empty())
			{
				if(!bRootSeen || bRootClosed)
					return false;	//text outside the root element
				//attach to the innermost enclosing outline, if any;
				//other text (e.g. head/title) is ignored
				for(int i=(int)lstStack.size()-1; i>=0; i--)
				{
					if(lstStack[i].nOutlineIdx >= 0)
					{
						lstNodes[lstStack[i].nOutlineIdx].strContent += strText;
						break;
					}
				}
			}
			nPos = nEnd;
			continue;
		}

		//comment, CDATA, processing instruction, DOCTYPE
		if(str.compare(nPos, 4, "<!--") == 0)
		{
			size_t nEnd = str.find("-->", nPos + 4);
			if(nEnd == std::string::npos)
				return false;
			nPos = nEnd + 3;
			continue;
		}
		if(str.compare(nPos, 9, "<![CDATA[") == 0)
		{
			size_t nEnd = str.find("]]>", nPos + 9);
			if(nEnd == std::string::npos)
				return false;
			std::string strText = str.substr(nPos + 9, nEnd - (nPos + 9));
			if(!OpmlTrim(strText).empty())
			{
				if(!bRootSeen || bRootClosed)
					return false;
				for(int i=(int)lstStack.size()-1; i>=0; i--)
				{
					if(lstStack[i].nOutlineIdx >= 0)
					{
						lstNodes[lstStack[i].nOutlineIdx].strContent += strText;
						break;
					}
				}
			}
			nPos = nEnd + 3;
			continue;
		}
		if(str.compare(nPos, 2, "<?") == 0)
		{
			size_t nEnd = str.find("?>", nPos + 2);
			if(nEnd == std::string::npos)
				return false;
			nPos = nEnd + 2;
			continue;
		}
		if(str.compare(nPos, 2, "<!") == 0)
		{
			//DOCTYPE or other declaration, may contain [ ... ]
			size_t i = nPos + 2;
			int nBracket = 0;
			bool bDone = false;
			while(i < str.size())
			{
				if('[' == str[i]) nBracket++;
				else if(']' == str[i] && nBracket > 0) nBracket--;
				else if('>' == str[i] && 0 == nBracket) { bDone = true; break; }
				i++;
			}
			if(!bDone)
				return false;
			nPos = i + 1;
			continue;
		}

		//closing tag
		if(str.compare(nPos, 2, "</") == 0)
		{
			size_t i = nPos + 2;
			size_t nStart = i;
			while(i < str.size() && OpmlIsNameChar(str[i], i == nStart))
				i++;
			if(i == nStart)
				return false;
			std::string strName = str.substr(nStart, i - nStart);
			while(i < str.size() && (' ' == str[i] || '\t' == str[i] ||
									 '\n' == str[i] || '\r' == str[i]))
				i++;
			if(i >= str.size() || '>' != str[i])
				return false;
			i++;
			if(lstStack.empty() || lstStack.back().strName != strName)
				return false;	//mismatched closing tag
			lstStack.pop_back();
			if(lstStack.empty())
				bRootClosed = true;
			nPos = i;
			continue;
		}

		//opening tag
		size_t i = nPos + 1;
		size_t nStart = i;
		while(i < str.size() && OpmlIsNameChar(str[i], i == nStart))
			i++;
		if(i == nStart)
			return false;
		std::string strName = str.substr(nStart, i - nStart);

		if(bRootClosed)
			return false;	//second root element
		if(!bRootSeen)
		{
			if(strName != "opml")
				return false;
			bRootSeen = true;
		}

		//attributes
		std::vector<std::pair<std::string, std::string> > lstAttrs;
		bool bSelfClosing = false;
		bool bTagDone = false;
		while(i < str.size() && !bTagDone)
		{
			while(i < str.size() && (' ' == str[i] || '\t' == str[i] ||
									 '\n' == str[i] || '\r' == str[i]))
				i++;
			if(i >= str.size())
				return false;
			if('>' == str[i])
			{
				i++;
				bTagDone = true;
			}
			else if('/' == str[i] && i + 1 < str.size() && '>' == str[i+1])
			{
				i += 2;
				bSelfClosing = true;
				bTagDone = true;
			}
			else
			{
				size_t nAttrStart = i;
				while(i < str.size() && OpmlIsNameChar(str[i], i == nAttrStart))
					i++;
				if(i == nAttrStart)
					return false;
				std::string strAttr = str.substr(nAttrStart, i - nAttrStart);
				while(i < str.size() && (' ' == str[i] || '\t' == str[i]))
					i++;
				if(i >= str.size() || '=' != str[i])
					return false;
				i++;
				while(i < str.size() && (' ' == str[i] || '\t' == str[i]))
					i++;
				if(i >= str.size() || ('"' != str[i] && '\'' != str[i]))
					return false;
				char cQuote = str[i];
				i++;
				size_t nValStart = i;
				while(i < str.size() && cQuote != str[i])
				{
					if('<' == str[i])
						return false;	//raw '<' in attribute value
					i++;
				}
				if(i >= str.size())
					return false;	//unclosed attribute value
				std::string strRawVal = str.substr(nValStart, i - nValStart);
				i++;	//closing quote
				std::string strVal;
				if(!OpmlDecodeEntities(strRawVal, strVal, true))
					return false;
				for(size_t a=0; a<lstAttrs.size(); a++)
					if(lstAttrs[a].first == strAttr)
						return false;	//duplicate attribute
				lstAttrs.push_back(std::make_pair(strAttr, strVal));
			}
		}
		if(!bTagDone)
			return false;

		int nOutlineIdx = -1;
		if(strName == "outline")
		{
			//outlines inside <head> are not document content
			bool bInHead = false;
			int nDepth = 0;
			for(size_t s=0; s<lstStack.size(); s++)
			{
				if(lstStack[s].strName == "head")
					bInHead = true;
				if(lstStack[s].nOutlineIdx >= 0)
					nDepth++;
			}
			if(!bInHead)
			{
				if(nDepth > 1000)
					return false;
				OpmlNode node;
				node.nDepth = nDepth;
				std::string strText, strTitle, strNote, strNoteAlt;
				bool bHasText = false, bHasTitle = false;
				bool bHasNote = false, bHasNoteAlt = false;
				for(size_t a=0; a<lstAttrs.size(); a++)
				{
					if(lstAttrs[a].first == "text")
						{ strText = lstAttrs[a].second; bHasText = true; }
					else if(lstAttrs[a].first == "title")
						{ strTitle = lstAttrs[a].second; bHasTitle = true; }
					else if(lstAttrs[a].first == "_note")
						{ strNote = lstAttrs[a].second; bHasNote = true; }
					else if(lstAttrs[a].first == "note")
						{ strNoteAlt = lstAttrs[a].second; bHasNoteAlt = true; }
				}
				node.strTitle = (bHasText && !strText.empty()) ? strText : (bHasTitle ? strTitle : strText);
				node.strText = (bHasNote && !strNote.empty()) ? strNote : (bHasNoteAlt ? strNoteAlt : strNote);
				nOutlineIdx = (int)lstNodes.size();
				lstNodes.push_back(node);
			}
		}

		if(bSelfClosing)
		{
			if(lstStack.empty())
				bRootClosed = true;	//<opml/> with no outlines
		}
		else
		{
			OpmlElem elem;
			elem.strName = strName;
			elem.nOutlineIdx = nOutlineIdx;
			lstStack.push_back(elem);
		}
		nPos = i;
	}

	if(!bRootSeen || !lstStack.empty())
		return false;	//empty file or unclosed elements
	if(lstNodes.empty())
		return false;	//valid OPML but no outlines

	//merge element text content into node text
	for(size_t i=0; i<lstNodes.size(); i++)
	{
		std::string strContent = OpmlTrim(lstNodes[i].strContent);
		if(!strContent.empty())
		{
			if(lstNodes[i].strText.empty())
				lstNodes[i].strText = strContent;
			else
				lstNodes[i].strText += "\n" + strContent;
		}
		lstNodes[i].strContent.clear();
	}

	return true;
}
// === END pure parser ===

//declared encoding from the XML declaration, "" if none
static std::string GetDeclaredEncoding(const std::string &str)
{
	size_t nPos = str.find("<?xml");
	if(nPos == std::string::npos || nPos > 4)
		return std::string();
	size_t nEnd = str.find("?>", nPos);
	if(nEnd == std::string::npos)
		return std::string();
	std::string strDecl = str.substr(nPos, nEnd - nPos);
	for(size_t i=0; i<strDecl.size(); i++)
		if(strDecl[i] >= 'A' && strDecl[i] <= 'Z')
			strDecl[i] = strDecl[i] - 'A' + 'a';
	size_t nEnc = strDecl.find("encoding");
	if(nEnc == std::string::npos)
		return std::string();
	nEnc += 8;
	while(nEnc < strDecl.size() && (' ' == strDecl[nEnc] || '\t' == strDecl[nEnc]))
		nEnc++;
	if(nEnc >= strDecl.size() || '=' != strDecl[nEnc])
		return std::string();
	nEnc++;
	while(nEnc < strDecl.size() && (' ' == strDecl[nEnc] || '\t' == strDecl[nEnc]))
		nEnc++;
	if(nEnc >= strDecl.size() || ('"' != strDecl[nEnc] && '\'' != strDecl[nEnc]))
		return std::string();
	char cQuote = strDecl[nEnc];
	size_t nValEnd = strDecl.find(cQuote, nEnc + 1);
	if(nValEnd == std::string::npos)
		return std::string();
	return strDecl.substr(nEnc + 1, nValEnd - nEnc - 1);
}

FormatIO_Opml::FormatIO_Opml()
{
}

FormatIO_Opml::~FormatIO_Opml()
{
}

int FormatIO_Opml::Load(const char *szFile, NoteDocument &doc)
{
	m_pDoc = &doc;  //store pointer

	FILE *pInFile = fopen(szFile, "rb");
	if(NULL == pInFile)
		return DOC_LOAD_NOT_FOUND;

	std::string strContent;
	char szBuffer[8192];
	size_t nRead;
	while(0 < (nRead = fread(szBuffer, 1, sizeof(szBuffer), pInFile)))
	{
		strContent.append(szBuffer, nRead);
		RunLoop();	//enable progress painting events
	}
	bool bReadError = (0 != ferror(pInFile));
	fclose(pInFile);
	if(bReadError)
		return DOC_LOAD_ERROR;

	//convert non-UTF-8 input (UTF-16 BOM or declared encoding)
	std::string strEncoding;
	if(strContent.size() >= 2 &&
	   (unsigned char)strContent[0] == 0xFF &&
	   (unsigned char)strContent[1] == 0xFE)
		strEncoding = "UTF-16LE";
	else if(strContent.size() >= 2 &&
			(unsigned char)strContent[0] == 0xFE &&
			(unsigned char)strContent[1] == 0xFF)
		strEncoding = "UTF-16BE";
	else
	{
		std::string strDeclared = GetDeclaredEncoding(strContent);
		if(!strDeclared.empty() &&
		   strDeclared != "utf-8" && strDeclared != "utf8" &&
		   strDeclared != "us-ascii" && strDeclared != "ascii")
			strEncoding = strDeclared;
	}
	if(!strEncoding.empty())
	{
		gsize nWritten = 0;
		gchar *szConverted = g_convert(strContent.c_str(), (gssize)strContent.size(),
									   "UTF-8", strEncoding.c_str(),
									   NULL, &nWritten, NULL);
		if(NULL == szConverted)
			return DOC_LOAD_FORMAT_ERROR;
		strContent.assign(szConverted, nWritten);
		g_free(szConverted);
	}

	std::vector<OpmlNode> lstNodes;
	if(!ParseOpml(strContent, lstNodes))
		return DOC_LOAD_FORMAT_ERROR;

	//parse succeeded, now replace document contents
	doc.Clear();
	std::vector<int> lstParentID;	//node ID by depth
	for(size_t i=0; i<lstNodes.size(); i++)
	{
		int nDepth = lstNodes[i].nDepth;
		int nParentID = (nDepth > 0) ? lstParentID[nDepth-1] : -1;
		doc.NodeInsert(nParentID, -1);
		int nIdx = doc.GetNodeCount() - 1;
		doc.GetNodeByIdx(nIdx).SetTitle(lstNodes[i].strTitle.c_str());
		doc.GetNodeByIdx(nIdx).SetText(lstNodes[i].strText.c_str());
		if((int)lstParentID.size() < nDepth + 1)
			lstParentID.resize(nDepth + 1, -1);
		lstParentID[nDepth] = doc.GetNodeByIdx(nIdx).m_nID;
	}

	return DOC_LOAD_OK;
}

int FormatIO_Opml::Save(const char *szFile, NoteDocument &doc)
{
	FILE *pOutFile = fopen(szFile, "w");
	if(NULL == pOutFile)
		return DOC_SAVE_ERR_FILE_OPEN;

	fprintf(pOutFile, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
	fprintf(pOutFile, "<opml version=\"2.0\">\n");
	fprintf(pOutFile, "  <head>\n    <title>NoteCase export</title>\n  </head>\n");
	fprintf(pOutFile, "  <body>\n");

	DocumentIterator it(doc);
	int nCnt = doc.GetNodeCount();
	int nPrevDepth = -1;
	std::vector<int> lstOpen; //depths with an open <outline> awaiting children

	for(int i=0; i<nCnt; i++)
	{
		int nIdx = it.RecursiveIdx2NodeIdx(i);
		ASSERT(nIdx >= 0);
		if(nIdx < 0)
			continue;

		NoteNode &theNote = doc.GetNodeByIdx(nIdx);
		int nDepth = NodeDepth(doc, nIdx);

		//close outlines that cannot contain this node
		while(!lstOpen.empty() && lstOpen.back() >= nDepth)
		{
			int nOpenDepth = lstOpen.back();
			lstOpen.pop_back();
			std::string strIndent(4 + nOpenDepth*2, ' ');
			fprintf(pOutFile, "%s</outline>\n", strIndent.c_str());
		}

		std::string strIndent(4 + nDepth*2, ' ');
		std::string strTitle = EscapeXmlAttr(theNote.GetTitle());
		std::string strText  = EscapeXmlAttr(theNote.GetText());

		//node is a leaf if the next node is not deeper
		bool bLeaf = true;
		if(i+1 < nCnt)
		{
			int nNextIdx = it.RecursiveIdx2NodeIdx(i+1);
			if(nNextIdx >= 0 && NodeDepth(doc, nNextIdx) > nDepth)
				bLeaf = false;
		}

		if(strText.size() > 0)
			fprintf(pOutFile, "%s<outline text=\"%s\" _note=\"%s\"%s>\n",
				strIndent.c_str(), strTitle.c_str(), strText.c_str(), bLeaf ? "/" : "");
		else
			fprintf(pOutFile, "%s<outline text=\"%s\"%s>\n",
				strIndent.c_str(), strTitle.c_str(), bLeaf ? "/" : "");

		if(!bLeaf)
			lstOpen.push_back(nDepth);
		nPrevDepth = nDepth;
	}
	(void)nPrevDepth;

	while(!lstOpen.empty())
	{
		int nOpenDepth = lstOpen.back();
		lstOpen.pop_back();
		std::string strIndent(4 + nOpenDepth*2, ' ');
		fprintf(pOutFile, "%s</outline>\n", strIndent.c_str());
	}

	fprintf(pOutFile, "  </body>\n</opml>\n");

	bool bError = (0 != fflush(pOutFile)) || (0 != ferror(pOutFile));
	if(0 != fclose(pOutFile))
		bError = true;
	if(bError)
		return DOC_SAVE_ERROR;
	return DOC_SAVE_OK;
}
