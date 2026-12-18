////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: Implements plain text format I/O
////////////////////////////////////////////////////////////////////////////

#include "FormatIOTxt.h"
#include "DocumentIterator.h"
#include "debug.h"
#include <stdio.h>	//fopen
#include <string>
#include <vector>

#ifdef _WIN32
 #ifndef __MINGW32__
   #ifndef snprintf
    #define snprintf _snprintf
   #endif
 #endif
#endif

#include "../support.h"	//TOFIX dependent on non-core

FormatIO_Txt::FormatIO_Txt()
{
}

FormatIO_Txt::~FormatIO_Txt()
{
}

// === BEGIN pure detection (test harness) ===
// Everything between the BEGIN/END markers depends only on the
// standard library, so it can be extracted and unit tested as is.

static std::string TxtToLower(const std::string &str)
{
	std::string strOut = str;
	for(size_t i=0; i<strOut.size(); i++)
		if(strOut[i] >= 'A' && strOut[i] <= 'Z')
			strOut[i] = strOut[i] - 'A' + 'a';
	return strOut;
}

static std::string TxtBaseName(const std::string &strPath)
{
	size_t nSlash = strPath.find_last_of("/\\");
	if(nSlash != std::string::npos)
		return strPath.substr(nSlash + 1);
	return strPath;
}

static bool TxtIsShellName(const std::string &strName)
{
	return strName == "sh"   || strName == "bash" ||
	       strName == "dash" || strName == "ash"  ||
	       strName == "zsh"  || strName == "ksh"  ||
	       strName == "mksh" || strName == "pdksh";
}

// python, python2, python3, python3.11, ...
static bool TxtIsPythonName(const std::string &strName)
{
	if(strName.compare(0, 6, "python") != 0)
		return false;
	for(size_t i=6; i<strName.size(); i++)
		if(!((strName[i] >= '0' && strName[i] <= '9') || strName[i] == '.'))
			return false;
	return true;
}

// Language from a shebang on the first line, "" if none.
// Handles #!/bin/sh, #!/bin/bash, #!/usr/bin/env bash,
// #!/usr/bin/env -S bash -e, #!/bin/busybox sh,
// #!/usr/bin/python, #!/usr/bin/env python3 and similar.
static std::string TxtShebangLanguage(const std::string &strContent)
{
	size_t nPos = 0;
	//skip UTF-8 BOM
	if(strContent.size() >= 3 &&
	   (unsigned char)strContent[0] == 0xEF &&
	   (unsigned char)strContent[1] == 0xBB &&
	   (unsigned char)strContent[2] == 0xBF)
		nPos = 3;
	if(strContent.size() < nPos + 2 ||
	   strContent[nPos] != '#' || strContent[nPos+1] != '!')
		return "";
	nPos += 2;

	//first line only
	size_t nEnd = strContent.find('\n', nPos);
	std::string strLine = strContent.substr(nPos,
		(nEnd == std::string::npos) ? std::string::npos : nEnd - nPos);

	//split into whitespace separated tokens
	std::vector<std::string> lstTok;
	size_t i = 0;
	while(i < strLine.size())
	{
		while(i < strLine.size() &&
		      (strLine[i] == ' ' || strLine[i] == '\t' || strLine[i] == '\r'))
			i++;
		if(i >= strLine.size())
			break;
		size_t nStart = i;
		while(i < strLine.size() &&
		      strLine[i] != ' ' && strLine[i] != '\t' && strLine[i] != '\r')
			i++;
		lstTok.push_back(strLine.substr(nStart, i - nStart));
	}
	if(lstTok.empty())
		return "";

	std::string strInterp = TxtToLower(TxtBaseName(lstTok[0]));
	size_t nNext = 1;
	if(strInterp == "env")
	{
		//skip env options (-S, -i, -u NAME...) and VAR=value pairs
		while(nNext < lstTok.size())
		{
			const std::string &strTok = lstTok[nNext];
			if(strTok.size() > 1 && strTok[0] == '-')
			{
				nNext++;
				//options taking a separate argument
				if((strTok == "-u" || strTok == "--unset") &&
				   nNext < lstTok.size())
					nNext++;
				continue;
			}
			if(strTok.find('=') != std::string::npos &&
			   strTok.find('/') == std::string::npos)
			{
				nNext++;
				continue;
			}
			break;
		}
		if(nNext >= lstTok.size())
			return "";
		strInterp = TxtToLower(TxtBaseName(lstTok[nNext]));
		nNext++;
	}
	if(strInterp == "busybox")
	{
		//#!/bin/busybox sh -- applet name decides
		if(nNext < lstTok.size() &&
		   TxtIsShellName(TxtToLower(TxtBaseName(lstTok[nNext]))))
			return "bash";
		return "";
	}
	if(TxtIsShellName(strInterp))
		return "bash";
	if(TxtIsPythonName(strInterp))
		return "python";
	return "";
}

// "bash", "c", "python" or "" from file name extension, else shebang.
static std::string TxtDetectLanguage(const std::string &strFile,
                                     const std::string &strContent)
{
	std::string strName = TxtToLower(TxtBaseName(strFile));
	size_t nDot = strName.find_last_of('.');
	if(nDot != std::string::npos && nDot > 0)
	{
		std::string strExt = strName.substr(nDot);
		if(strExt == ".sh" || strExt == ".bash")
			return "bash";
		if(strExt == ".c" || strExt == ".h")
			return "c";
		if(strExt == ".py")
			return "python";
	}
	return TxtShebangLanguage(strContent);
}

static bool TxtIsValidUtf8(const std::string &str)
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
		if((c & 0xE0) == 0xC0)      nLen = 2;
		else if((c & 0xF0) == 0xE0) nLen = 3;
		else if((c & 0xF8) == 0xF0) nLen = 4;
		else
			return false;
		if(i + nLen > str.size())
			return false;
		for(int j=1; j<nLen; j++)
			if(((unsigned char)str[i+j] & 0xC0) != 0x80)
				return false;
		i += nLen;
	}
	return true;
}

// CRLF and lone CR become LF (source files only, plain txt
// import keeps its content exactly as before).
static std::string TxtNormalizeNewlines(const std::string &str)
{
	std::string strOut;
	strOut.reserve(str.size());
	for(size_t i=0; i<str.size(); i++)
	{
		if(str[i] == '\r')
		{
			strOut += '\n';
			if(i + 1 < str.size() && str[i+1] == '\n')
				i++;
		}
		else
			strOut += str[i];
	}
	return strOut;
}

// === END pure detection (test harness) ===

bool TxtHasScriptShebang(const char *szFile)
{
	FILE *pInFile = fopen(szFile, "rb");
	if(NULL == pInFile)
		return false;
	char szBuffer[512];
	size_t nRead = fread(szBuffer, 1, sizeof(szBuffer), pInFile);
	fclose(pInFile);
	if(nRead == 0)
		return false;
	return !TxtShebangLanguage(std::string(szBuffer, nRead)).empty();
}

int FormatIO_Txt::Load(const char *szFile, NoteDocument &doc)
{
	m_pDoc = &doc;  //store pointer

	FILE *pInFile = fopen(szFile, "rb");
	if(NULL == pInFile)
		return DOC_LOAD_NOT_FOUND;

	//read the whole file first, so a bad file changes nothing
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

	//binary file: refuse instead of importing garbage
	if(strContent.find('\0') != std::string::npos)
		return DOC_LOAD_FORMAT_ERROR;

	//shell/C/Python source by extension, or script by shebang
	//(EasyOS scripts usually have no .sh extension)
	std::string strLanguage = TxtDetectLanguage(szFile, strContent);
	bool bSource = !strLanguage.empty();

	if(bSource)
	{
		//source must be valid UTF-8 for the editor/highlighter
		if(!TxtIsValidUtf8(strContent))
			return DOC_LOAD_FORMAT_ERROR;

		//strip UTF-8 BOM, normalize CRLF/CR line endings
		if(strContent.size() >= 3 &&
		   (unsigned char)strContent[0] == 0xEF &&
		   (unsigned char)strContent[1] == 0xBB &&
		   (unsigned char)strContent[2] == 0xBF)
			strContent.erase(0, 3);
		strContent = TxtNormalizeNewlines(strContent);
	}

	//clear old document contents
	doc.Clear();

	//create new node - load entire file as a single node
	m_pDoc->NodeInsert(-1, -1);  //TOFIX error report
	int nIdx = m_pDoc->GetNodeCount()-1;
	NoteNode &node = m_pDoc->GetNodeByIdx(nIdx);
	if(bSource)
	{
		std::string strTitle = TxtBaseName(szFile);
		if(strTitle.empty())
			strTitle = _("New node");
		node.SetTitle(strTitle.c_str());
		node.GetSourceLanguage() = strLanguage;
	}
	else
		node.SetTitle(_("New node"));
	node.GetText() = strContent;

	return DOC_LOAD_OK;
}

int FormatIO_Txt::Save(const char *szFile, NoteDocument &doc)
{
	FILE *pOutFile = fopen(szFile, "w");
	if(NULL == pOutFile)
		return DOC_SAVE_ERR_FILE_OPEN;

	DocumentIterator it(doc);

	//write node contents in depth search order (recursive index)
	int nCnt = doc.GetNodeCount();

	for(int i=0; i<nCnt; i++)
	{
		int nIdx = it.RecursiveIdx2NodeIdx(i);
		ASSERT(nIdx >= 0);

		//calculate depth info "2.1.5"
		int nIdxTmp = nIdx;
		std::string strIndex;
		char szBuffer[20];
		for(;;)
		{
			NoteNode &note = doc.GetNodeByIdx(nIdxTmp);

			// add current sibling at the start of the string
			int nSIB = note.m_nSiblingIdx;
			snprintf(szBuffer, sizeof(szBuffer), "%d.", nSIB+1);
			std::string strTmp(strIndex);
			strIndex  = szBuffer;
			strIndex += strTmp;

			// go to parent node
			int nPID = note.m_nParentID;
			if(nPID < 0)
				break;
			nIdxTmp = doc.GetIdxFromID(nPID);
		}
		strIndex.erase(strIndex.begin()+strIndex.size()-1);

		NoteNode &theNote = doc.GetNodeByIdx(nIdx);

		size_t nRes;

		//write node title line
		std::string strTitle = theNote.GetTitle();
		nRes = fwrite("* ", 2, 1, pOutFile);
		nRes = fwrite(strIndex.c_str(), strIndex.size(), 1, pOutFile);
		nRes = fwrite(": ", 2, 1, pOutFile);
		if(strTitle.size() > 0)
			nRes = fwrite(strTitle.c_str(), strTitle.size(), 1, pOutFile);
		nRes = fwrite("\n\n", 2, 1, pOutFile);
		//fprintf(pOutFile, "* %s: %s\n\n", strIndex.c_str(), strTitle.c_str());

		//write	node contents
		std::string strText = theNote.GetText();
		if(strText.size() > 0)
			nRes = fwrite(strText.c_str(), strText.size(), 1, pOutFile);
		nRes = fwrite("\n\n", 2, 1, pOutFile);
		//fprintf(pOutFile, "%s\n\n", theNote.GetText().c_str());
	}

	bool bError = (0 != fflush(pOutFile)) || (0 != ferror(pOutFile));
	if(0 != fclose(pOutFile))
		bError = true;
	if(bError)
		return DOC_SAVE_ERROR;
	return DOC_SAVE_OK;
}
