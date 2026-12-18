// Test harness: real NoteCase document library + stand-ins for the GUI parts.
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <signal.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <fstream>
#include <sstream>
#include "lib/NoteDocument.h"
#include "lib/IniFile.h"
#include "gui/ProgressDlg.h"

// ---- GUI stand-ins ----
GtkWidget *window1 = NULL;
IniFile g_objIni;
bool g_bExportDataAsSeparateFile = false;
int gtkMessageBox(const char *szText, int, int){ return GTK_RESPONSE_YES; }
ProgressDlg::ProgressDlg(int, const char *, GtkWidget *, bool){}
ProgressDlg::~ProgressDlg(){}
void ProgressDlg::SetTotalSize(int){} void ProgressDlg::SetCurrentSize(int){}
void ProgressDlg::Close(){} void ProgressDlg::DoCreateWindow(){} void ProgressDlg::OnCancel(){}
int ProgressDlg::m_nTotalSize=0; int ProgressDlg::m_nCurrentSize=0; bool ProgressDlg::m_bCanceled=false;
extern "C" {
gboolean gtk_main_iteration_do(gboolean){ return FALSE; }
gboolean gdk_color_parse(const gchar *, GdkColor *){ return FALSE; }
GtkTextTag *gtk_text_buffer_create_tag(GtkTextBuffer *, const gchar *, const gchar *, ...){ return NULL; }
void gtk_text_buffer_apply_tag(GtkTextBuffer *, GtkTextTag *, const GtkTextIter *, const GtkTextIter *){}
void gtk_text_buffer_get_iter_at_offset(GtkTextBuffer *, GtkTextIter *, gint){}
GtkTextBuffer *gtk_text_view_get_buffer(GtkTextView *){ return NULL; }
gboolean gdk_pixbuf_save_to_buffer(GdkPixbuf *, gchar **, gsize *, const char *, GError **, ...){ return FALSE; }
gboolean gdk_pixbuf_save(GdkPixbuf *, const char *, const char *, GError **, ...){ return FALSE; }
GdkPixbuf *gdk_pixbuf_ref(GdkPixbuf *p){ return p; }
GdkPixbufLoader *gdk_pixbuf_loader_new(void){ return NULL; }
gboolean gdk_pixbuf_loader_write(GdkPixbufLoader *, const guchar *, gsize, GError **){ return FALSE; }
gboolean gdk_pixbuf_loader_close(GdkPixbufLoader *, GError **){ return FALSE; }
GdkPixbuf *gdk_pixbuf_loader_get_pixbuf(GdkPixbufLoader *){ return NULL; }
}
static const char *PassCb(const char *, bool){ return "salasana"; }

// ---- helpers ----
static int g_fail = 0;
#define CHECK(name, cond) do{ bool b_=(cond); printf("  %-4s %s\n", b_?"OK":"FAIL", name); if(!b_) g_fail++; }while(0)
static std::string slurp(const std::string &p){ std::ifstream f(p.c_str(), std::ios::binary); std::stringstream s; s<<f.rdbuf(); return s.str(); }
static bool exists(const std::string &p){ return 0==access(p.c_str(),0); }
static void spit(const std::string &p, const std::string &d){ std::ofstream f(p.c_str(), std::ios::binary); f<<d; }
static void limit(long n){ struct rlimit r; r.rlim_cur = n<0? RLIM_INFINITY : (rlim_t)n; r.rlim_max = RLIM_INFINITY; setrlimit(RLIMIT_FSIZE,&r); }

static void fill(NoteDocument &doc, int nNodes, const char *tag)
{
	doc.SetPassCallback(PassCb);
	unsigned s = 12345;
	for(int i=0;i<nNodes;i++){
		doc.NodeInsert(-1, -1);
		NoteNode &n = doc.GetNodeByIdx(doc.GetNodeCount()-1);
		char t[64]; snprintf(t,sizeof(t),"%s node %d",tag,i); n.SetTitle(t);
		std::string txt;
		for(int k=0;k<4000;k++){ s = s*1103515245u+12345u; txt += (char)('a' + (s>>16)%26); if(k%60==59) txt += '\n'; }
		txt += " END-"; txt += t;
		n.GetText() = txt;
	}
	doc.SetModified(true);
}
static bool roundtrip(const std::string &p, int nNodes, const char *tag, const char *pass=NULL)
{
	NoteDocument d; d.SetPassCallback(PassCb);
	if(DOC_LOAD_OK != d.Load(p.c_str(), pass)) return false;
	if((int)d.GetNodeCount()!=nNodes) return false;
	std::string txt = d.GetNodeByIdx(nNodes-1).GetText();
	char t[80]; snprintf(t,sizeof(t)," END-%s node %d",tag,nNodes-1);
	return txt.size()>strlen(t) && txt.find(t)!=std::string::npos;
}

int main(int argc, char **argv)
{
	signal(SIGXFSZ, SIG_IGN);
	std::string dir = argv[1];
	const char *exts[] = { ".ncd", ".nce" };
	for(int e=0;e<2;e++)
	{
		std::string ext = exts[e]; const char *pass = e? "salasana" : NULL;
		printf("== format %s\n", ext.c_str());

		// 1. normal save to a new file + reload
		std::string p = dir+"/doc"+ext;
		{ NoteDocument d; fill(d, 80, "v1");
		  int r = d.Save(p.c_str(), true, 0, pass);
		  CHECK("new file: save reports success", r==DOC_SAVE_OK);
		  CHECK("new file: document no longer marked modified", !d.IsModified());
		  CHECK("new file: reloads with all 80 nodes", roundtrip(p,80,"v1",pass)); }
		std::string v1 = slurp(p);

		// 2. stale, longer .part left by an interrupted save
		spit(p+".part", std::string(2*1024*1024, 'X'));
		{ NoteDocument d; fill(d, 60, "v2");
		  int r = d.Save(p.c_str(), true, 0, pass);
		  CHECK("stale .part: save reports success", r==DOC_SAVE_OK);
		  CHECK("stale .part: no .part file left", !exists(p+".part"));
		  CHECK("stale .part: saved file has no leftover garbage", slurp(p).find(std::string(64,'X'))==std::string::npos && slurp(p).size() < 1024*1024);
		  CHECK("stale .part: reloads with all 60 nodes", roundtrip(p,60,"v2",pass)); }
		std::string v2 = slurp(p);

		// 3. write failure (file size limit = disk-full style error) over an existing file
		{ NoteDocument d; fill(d, 120, "v3");
		  limit(64*1024);
		  int r = d.Save(p.c_str(), true, 0, pass);
		  limit(-1);
		  CHECK("write error: save reports failure", r!=DOC_SAVE_OK);
		  CHECK("write error: document still marked modified", d.IsModified());
		  CHECK("write error: old file byte-for-byte unchanged", slurp(p)==v2);
		  CHECK("write error: no .part file left", !exists(p+".part"));
		  CHECK("write error: old file still loads", roundtrip(p,60,"v2",pass));
		  // 3b. retry after the error goes away
		  r = d.Save(p.c_str(), true, 0, pass);
		  CHECK("retry after error: save reports success", r==DOC_SAVE_OK);
		  CHECK("retry after error: reloads with all 120 nodes", roundtrip(p,120,"v3",pass)); }
		std::string v3 = slurp(p);

		// 4. write failure to a brand new file
		std::string pn = dir+"/fresh"+ext;
		{ NoteDocument d; fill(d, 120, "v4");
		  limit(64*1024);
		  int r = d.Save(pn.c_str(), true, 0, pass);
		  limit(-1);
		  CHECK("write error, new file: save reports failure", r!=DOC_SAVE_OK);
		  CHECK("write error, new file: document still marked modified", d.IsModified());
		  CHECK("write error, new file: no truncated file left behind", !exists(pn)); }

		// 5. backup files
		{ NoteDocument d; fill(d, 30, "v5");
		  int r = d.Save(p.c_str(), true, 1, pass);
		  CHECK("backup: save reports success", r==DOC_SAVE_OK);
		  CHECK("backup: .bak1 holds the previous version", slurp(p+".bak1")==v3);
		  CHECK("backup: reloads with all 30 nodes", roundtrip(p,30,"v5",pass)); }

		// 6. write failure with backups enabled
		std::string v5 = slurp(p);
		{ NoteDocument d; fill(d, 120, "v6");
		  limit(64*1024);
		  int r = d.Save(p.c_str(), true, 1, pass);
		  limit(-1);
		  CHECK("write error + backup: save reports failure", r!=DOC_SAVE_OK);
		  CHECK("write error + backup: current file unchanged", slurp(p)==v5);
		  CHECK("write error + backup: backup unchanged", slurp(p+".bak1")==v3); }
	}

	// 7. HTML export
	printf("== HTML export\n");
	{ std::string p = dir+"/export.html";
	  NoteDocument d; fill(d, 40, "h1");
	  int r = d.Save(p.c_str(), true, 0, NULL, FORMAT_HTML);
	  CHECK("html: export reports success", r==DOC_SAVE_OK && slurp(p).find("</HTML>")!=std::string::npos);
	  std::string old = slurp(p);
	  NoteDocument d2; fill(d2, 120, "h2");
	  limit(64*1024);
	  r = d2.Save(p.c_str(), true, 0, NULL, FORMAT_HTML);
	  limit(-1);
	  CHECK("html write error: export reports failure", r!=DOC_SAVE_OK);
	  CHECK("html write error: earlier export unchanged", slurp(p)==old); }

	// 8. text formats
	printf("== TXT / Markdown / OPML\n");
	{ const char *x[] = {".txt",".md",".opml"};
	  for(int i=0;i<3;i++){
		std::string p = dir+"/t"+x[i];
		NoteDocument d; fill(d, 120, "t");
		limit(64*1024);
		int r = d.Save(p.c_str(), false, 0, NULL);
		limit(-1);
		char nm[80]; snprintf(nm,sizeof(nm),"%s write error: reports failure, no partial file", x[i]);
		CHECK(nm, r!=DOC_SAVE_OK && !exists(p));
		r = d.Save(p.c_str(), false, 0, NULL);
		snprintf(nm,sizeof(nm),"%s normal save succeeds", x[i]);
		CHECK(nm, r==DOC_SAVE_OK && exists(p));
	  } }

	// 9. settings file
	printf("== settings file (INI)\n");
	{ std::string p = dir+"/notecase.ini";
	  IniFile ini; ini.SetPath(p.c_str());
	  ini.SetValue("Export", "PostExport", "Convert to PDF");
	  CHECK("ini: normal save succeeds", ini.Save() && slurp(p).find("PostExport=Convert to PDF")!=std::string::npos);
	  std::string old = slurp(p);
	  for(int i=0;i<3000;i++){ char k[40]; snprintf(k,sizeof(k),"Key%d",i); ini.SetValue("Cache", k, "some longer value to fill the file"); }
	  limit(8*1024);
	  bool r = ini.Save();
	  limit(-1);
	  CHECK("ini write error: save reports failure", !r);
	  CHECK("ini write error: old settings file unchanged", slurp(p)==old);
	  CHECK("ini write error: no temporary file left", !exists(p+".tmp"));
	  CHECK("ini retry after error: save succeeds", ini.Save());
	  IniFile ini2; std::string v;
	  CHECK("ini retry after error: all settings reload", ini2.Load(p.c_str()) && ini2.GetValue("Cache","Key2999",v,"") && v=="some longer value to fill the file"); }

	printf("FAILED CHECKS: %d\n", g_fail);
	return g_fail?1:0;
}
int InternalIcon_Name2Index(const char *){ return -1; }
const char *InternalIcon_Index2Name(int){ return NULL; }
