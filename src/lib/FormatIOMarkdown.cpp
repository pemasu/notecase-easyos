////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: Implements Markdown format I/O (reading and writing)
////////////////////////////////////////////////////////////////////////////

#include "FormatIOMarkdown.h"
#include "DocumentIterator.h"
#include "debug.h"
#include <stdio.h>	//fopen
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

// escape leading '#' at line starts so note text is not read as headings
static std::string EscapeMarkdownText(const std::string &strText)
{
	std::string strOut;
	bool bLineStart = true;
	for(size_t i=0; i<strText.size(); i++)
	{
		char c = strText[i];
		if(bLineStart && '#' == c)
			strOut += '\\';
		strOut += c;
		bLineStart = ('\n' == c);
	}
	return strOut;
}

// === BEGIN pure parser (test harness) ===
// Everything between the BEGIN/END markers depends only on the
// standard library, so it can be extracted and unit tested as is.

struct MdNode
{
	int nDepth;
	std::string strTitle;
	std::string strText;
	MdNode() : nDepth(0) {}
};

static bool MdIsValidUtf8(const std::string &str)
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
		//reject overlong forms, surrogates and out of range values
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

static std::string MdTrim(const std::string &str)
{
	size_t nBegin = 0;
	while(nBegin < str.size() && (' ' == str[nBegin] || '\t' == str[nBegin]))
		nBegin++;
	size_t nEnd = str.size();
	while(nEnd > nBegin && (' ' == str[nEnd-1] || '\t' == str[nEnd-1]))
		nEnd--;
	return str.substr(nBegin, nEnd - nBegin);
}

static bool MdIsBlank(const std::string &str)
{
	return MdTrim(str).empty();
}

//join text lines, drop leading/trailing blank lines, unescape "\#"
static std::string MdNormalizeText(const std::vector<std::string> &lstLines)
{
	size_t nBegin = 0;
	while(nBegin < lstLines.size() && MdIsBlank(lstLines[nBegin]))
		nBegin++;
	size_t nEnd = lstLines.size();
	while(nEnd > nBegin && MdIsBlank(lstLines[nEnd-1]))
		nEnd--;

	std::string strOut;
	for(size_t i=nBegin; i<nEnd; i++)
	{
		if(i > nBegin)
			strOut += '\n';
		const std::string &strLine = lstLines[i];
		if(strLine.size() >= 2 && '\\' == strLine[0] && '#' == strLine[1])
			strOut += strLine.substr(1);
		else
			strOut += strLine;
	}
	return strOut;
}

//ATX heading "# Title" .. "###### Title" (up to 3 leading spaces).
//Returns heading level 1..6, or 0 if the line is not a heading.
static int MdHeadingLevel(const std::string &strLine, std::string &strTitle)
{
	size_t i = 0;
	while(i < strLine.size() && ' ' == strLine[i] && i < 4)
		i++;
	if(i > 3)
		return 0;
	size_t nStart = i;
	while(i < strLine.size() && '#' == strLine[i])
		i++;
	size_t nLevel = i - nStart;
	if(nLevel < 1 || nLevel > 6)
		return 0;
	if(i < strLine.size() && ' ' != strLine[i] && '\t' != strLine[i])
		return 0;	//"#tag" is text, not a heading
	strTitle = (i < strLine.size()) ? MdTrim(strLine.substr(i)) : std::string();
	return (int)nLevel;
}

//Bold-only line "**Title**", the form our export uses for nodes
//deeper than ######, optionally followed by an invisible depth
//marker "<!-- notecase-depth:N -->" written by the export so the
//exact depth survives a round trip. Returns true and fills the
//title; nMarkerDepth is -1 when there is no marker.
static bool MdBoldTitle(const std::string &strLine, std::string &strTitle, int &nMarkerDepth)
{
	nMarkerDepth = -1;
	std::string str = MdTrim(strLine);

	const std::string strMarker = " <!-- notecase-depth:";
	size_t nPos = str.rfind(strMarker);
	if(nPos != std::string::npos)
	{
		std::string strTail = str.substr(nPos + strMarker.size());
		const std::string strEnd = " -->";
		if(strTail.size() > strEnd.size() &&
		   strTail.compare(strTail.size() - strEnd.size(), strEnd.size(), strEnd) == 0)
		{
			std::string strNum = strTail.substr(0, strTail.size() - strEnd.size());
			int nDepth = 0;
			bool bOk = !strNum.empty();
			for(size_t i=0; i<strNum.size() && bOk; i++)
			{
				if(strNum[i] < '0' || strNum[i] > '9')
					bOk = false;
				else
				{
					nDepth = nDepth * 10 + (strNum[i] - '0');
					if(nDepth > 1000)
						bOk = false;
				}
			}
			if(bOk)
			{
				nMarkerDepth = nDepth;
				str = MdTrim(str.substr(0, nPos));
			}
		}
	}

	if(str.size() < 5)
		return false;
	if(str.compare(0, 2, "**") != 0)
		return false;
	if(str.compare(str.size() - 2, 2, "**") != 0)
		return false;
	std::string strInner = MdTrim(str.substr(2, str.size() - 4));
	if(strInner.empty())
		return false;
	if(strInner.find("**") != std::string::npos)
		return false;
	strTitle = strInner;
	return true;
}

//fenced code block delimiter (``` or ~~~, up to 3 leading spaces).
//Returns the fence character and run length, or 0 if not a fence.
static char MdFenceChar(const std::string &strLine, int &nRunLen)
{
	size_t i = 0;
	while(i < strLine.size() && ' ' == strLine[i] && i < 4)
		i++;
	if(i > 3 || i >= strLine.size())
		return 0;
	char c = strLine[i];
	if('`' != c && '~' != c)
		return 0;
	size_t nStart = i;
	while(i < strLine.size() && c == strLine[i])
		i++;
	nRunLen = (int)(i - nStart);
	if(nRunLen < 3)
		return 0;
	return c;
}

//Parse Markdown into a flat node list in document order.
//Headings #..###### become nodes, following text becomes node text.
//Text before the first heading becomes a root node titled with
//strFallbackTitle; a file without headings becomes a single node.
//Returns false on empty content or invalid UTF-8.
static bool ParseMarkdown(const std::string &strContent,
						  const std::string &strFallbackTitle,
						  std::vector<MdNode> &lstNodes)
{
	lstNodes.clear();
	std::string str = strContent;

	//strip UTF-8 BOM
	if(str.size() >= 3 &&
	   (unsigned char)str[0] == 0xEF &&
	   (unsigned char)str[1] == 0xBB &&
	   (unsigned char)str[2] == 0xBF)
		str.erase(0, 3);

	if(!MdIsValidUtf8(str))
		return false;

	//split into lines, accepting LF, CRLF and CR endings
	std::vector<std::string> lstLines;
	size_t nPos = 0;
	while(nPos < str.size())
	{
		size_t nEnd = nPos;
		while(nEnd < str.size() && '\n' != str[nEnd] && '\r' != str[nEnd])
			nEnd++;
		lstLines.push_back(str.substr(nPos, nEnd - nPos));
		if(nEnd < str.size() && '\r' == str[nEnd] &&
		   nEnd + 1 < str.size() && '\n' == str[nEnd+1])
			nEnd++;
		nPos = nEnd + 1;
	}

	std::vector<int> lstStack;	//heading levels of open nodes
	std::vector<std::string> lstText;	//text lines of current node
	std::vector<std::string> lstPreamble;
	bool bHaveNode = false;
	bool bInFence = false;
	char cFence = 0;
	int nFenceLen = 0;

	for(size_t i=0; i<lstLines.size(); i++)
	{
		const std::string &strLine = lstLines[i];

		//track fenced code blocks: no headings inside them
		int nRunLen = 0;
		char cF = MdFenceChar(strLine, nRunLen);
		if(bInFence)
		{
			if(cF == cFence && nRunLen >= nFenceLen && MdIsBlank(MdTrim(strLine).substr(nRunLen)))
				bInFence = false;
			(bHaveNode ? lstText : lstPreamble).push_back(strLine);
			continue;
		}
		if(cF)
		{
			bInFence = true;
			cFence = cF;
			nFenceLen = nRunLen;
			(bHaveNode ? lstText : lstPreamble).push_back(strLine);
			continue;
		}

		std::string strTitle;
		int nLevel = MdHeadingLevel(strLine, strTitle);
		int nMarkerDepth = -1;
		bool bBoldNode = false;
		if(0 == nLevel)
		{
			//bold-only line counts as a deeper node only in the
			//export shape: blank line before and after (or EOF),
			//and either a depth marker or a parent at depth >= 5
			bool bBlankBefore = (0 == i) || MdIsBlank(lstLines[i-1]);
			bool bBlankAfter = (i + 1 >= lstLines.size()) || MdIsBlank(lstLines[i+1]);
			if(bBlankBefore && bBlankAfter &&
			   MdBoldTitle(strLine, strTitle, nMarkerDepth) &&
			   (nMarkerDepth >= 0 || (bHaveNode && lstNodes.back().nDepth >= 5)))
			{
				bBoldNode = true;
				nLevel = (nMarkerDepth >= 0) ? nMarkerDepth + 1 : 7;
			}
		}

		if(nLevel > 0)
		{
			if(nLevel > 1001)
				return false;
			if(!bHaveNode)
			{
				//text before the first heading: root node of its own
				std::string strPre = MdNormalizeText(lstPreamble);
				if(!strPre.empty())
				{
					MdNode node;
					node.nDepth = 0;
					node.strTitle = strFallbackTitle;
					node.strText = strPre;
					lstNodes.push_back(node);
					lstStack.push_back(1);
				}
				lstPreamble.clear();
				bHaveNode = true;
			}
			else
			{
				lstNodes.back().strText = MdNormalizeText(lstText);
				lstText.clear();
			}

			while(!lstStack.empty() && lstStack.back() >= nLevel)
				lstStack.pop_back();

			MdNode node;
			node.nDepth = (int)lstStack.size();
			node.strTitle = strTitle;
			lstNodes.push_back(node);
			lstStack.push_back(nLevel);
			(void)bBoldNode;
		}
		else
		{
			(bHaveNode ? lstText : lstPreamble).push_back(strLine);
		}
	}

	if(bHaveNode)
	{
		lstNodes.back().strText = MdNormalizeText(lstText);
	}
	else
	{
		//no headings at all: whole file as a single node
		std::string strText = MdNormalizeText(lstPreamble);
		if(strText.empty())
			return false;	//empty file
		MdNode node;
		node.nDepth = 0;
		node.strTitle = strFallbackTitle;
		node.strText = strText;
		lstNodes.push_back(node);
	}

	return !lstNodes.empty();
}
// === END pure parser ===

FormatIO_Markdown::FormatIO_Markdown()
{
}

FormatIO_Markdown::~FormatIO_Markdown()
{
}

int FormatIO_Markdown::Load(const char *szFile, NoteDocument &doc)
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

	//fallback title from file name, without directory and extension
	std::string strTitle = szFile;
	size_t nSlash = strTitle.find_last_of("/\\");
	if(nSlash != std::string::npos)
		strTitle = strTitle.substr(nSlash + 1);
	size_t nDot = strTitle.find_last_of('.');
	if(nDot != std::string::npos && nDot > 0)
		strTitle = strTitle.substr(0, nDot);
	if(strTitle.empty())
		strTitle = "New node";

	std::vector<MdNode> lstNodes;
	if(!ParseMarkdown(strContent, strTitle, lstNodes))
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

int FormatIO_Markdown::Save(const char *szFile, NoteDocument &doc)
{
	FILE *pOutFile = fopen(szFile, "w");
	if(NULL == pOutFile)
		return DOC_SAVE_ERR_FILE_OPEN;

	DocumentIterator it(doc);
	int nCnt = doc.GetNodeCount();

	for(int i=0; i<nCnt; i++)
	{
		int nIdx = it.RecursiveIdx2NodeIdx(i);
		ASSERT(nIdx >= 0);
		if(nIdx < 0)
			continue;

		NoteNode &theNote = doc.GetNodeByIdx(nIdx);
		int nDepth = NodeDepth(doc, nIdx);

		//heading by tree depth, capped at ######, deeper nodes bold
		std::string strTitle = theNote.GetTitle();
		for(size_t j=0; j<strTitle.size(); j++)
			if('\n' == strTitle[j] || '\r' == strTitle[j])
				strTitle[j] = ' ';

		if(nDepth < 6)
		{
			std::string strHeading(nDepth+1, '#');
			fprintf(pOutFile, "%s %s\n\n", strHeading.c_str(), strTitle.c_str());
		}
		else
			//depth marker is an HTML comment: invisible when the
			//Markdown is rendered, lets import restore exact depth
			fprintf(pOutFile, "**%s** <!-- notecase-depth:%d -->\n\n",
				strTitle.c_str(), nDepth);

		std::string strText = EscapeMarkdownText(theNote.GetText());
		if(strText.size() > 0)
		{
			fwrite(strText.c_str(), strText.size(), 1, pOutFile);
			if('\n' != strText[strText.size()-1])
				fwrite("\n", 1, 1, pOutFile);
			fwrite("\n", 1, 1, pOutFile);
		}
	}

	bool bError = (0 != fflush(pOutFile)) || (0 != ferror(pOutFile));
	if(0 != fclose(pOutFile))
		bError = true;
	if(bError)
		return DOC_SAVE_ERROR;
	return DOC_SAVE_OK;
}
