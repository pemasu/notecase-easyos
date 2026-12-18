// Minimal GTK2 stand-in for building the document library in a test harness only.
#ifndef STUB_GTK_H
#define STUB_GTK_H
#include <glib.h>
#include <glib-object.h>
#include <pango/pango.h>
typedef struct _GtkWidget GtkWidget;
typedef struct _GtkTextTag GtkTextTag;
typedef struct _GtkTextView GtkTextView;
typedef struct _GtkTextBuffer GtkTextBuffer;
typedef struct _GtkTextMark GtkTextMark;
typedef struct _GtkCellRenderer GtkCellRenderer;
typedef struct _GdkPixbuf GdkPixbuf;
typedef struct _GdkPixbufLoader GdkPixbufLoader;
typedef struct { void *d[14]; } GtkTextIter;
typedef struct { guint32 pixel; guint16 red, green, blue; } GdkColor;
enum { GTK_BUTTONS_NONE, GTK_BUTTONS_OK, GTK_BUTTONS_CLOSE, GTK_BUTTONS_CANCEL, GTK_BUTTONS_YES_NO, GTK_BUTTONS_OK_CANCEL };
enum { GTK_MESSAGE_INFO, GTK_MESSAGE_WARNING, GTK_MESSAGE_QUESTION, GTK_MESSAGE_ERROR };
enum { GTK_RESPONSE_YES = -8, GTK_RESPONSE_NO = -9 };
#define GTK_CHECK_VERSION(a,b,c) 1
extern "C" {
gboolean gtk_main_iteration_do(gboolean blocking);
gboolean gdk_color_parse(const gchar *spec, GdkColor *color);
GtkTextTag *gtk_text_buffer_create_tag(GtkTextBuffer *b, const gchar *name, const gchar *first, ...);
void gtk_text_buffer_apply_tag(GtkTextBuffer *b, GtkTextTag *t, const GtkTextIter *s, const GtkTextIter *e);
void gtk_text_buffer_get_iter_at_offset(GtkTextBuffer *b, GtkTextIter *i, gint off);
GtkTextBuffer *gtk_text_view_get_buffer(GtkTextView *v);
gboolean gdk_pixbuf_save_to_buffer(GdkPixbuf *p, gchar **buf, gsize *sz, const char *type, GError **e, ...);
gboolean gdk_pixbuf_save(GdkPixbuf *p, const char *file, const char *type, GError **e, ...);
GdkPixbuf *gdk_pixbuf_ref(GdkPixbuf *p);
GdkPixbufLoader *gdk_pixbuf_loader_new(void);
gboolean gdk_pixbuf_loader_write(GdkPixbufLoader *l, const guchar *b, gsize n, GError **e);
gboolean gdk_pixbuf_loader_close(GdkPixbufLoader *l, GError **e);
GdkPixbuf *gdk_pixbuf_loader_get_pixbuf(GdkPixbufLoader *l);
}
#endif
