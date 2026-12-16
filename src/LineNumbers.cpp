////////////////////////////////////////////////////////////////////////////
// NoteCase notes manager project <http://notecase.sf.net>
//
// This code is licensed under BSD license.See "license.txt" for more details.
//
// File: line numbers in the text editor left margin
//
// The numbers are drawn into the GtkTextView left border window,
// the same place GtkSourceView used for its gutter. Only the
// lines intersecting the visible rectangle (and the exposed
// area) are drawn, using get_line_at_y/get_line_yrange, so the
// cost of a redraw does not depend on the size of the node:
// typing, scrolling and resizing in a several-thousand-line
// node only ever paint the few dozen numbers on screen.
// A wrapped paragraph gets its number on the first display row
// only, because the loop steps paragraph by paragraph.
////////////////////////////////////////////////////////////////////////////

#include "LineNumbers.h"
#include <stdio.h>
#include <pango/pangocairo.h>

static GtkWidget *g_pTextView = NULL;
static bool g_bEnabled = false;
static int g_nDigitWidth = 0;	//measured width of one digit, 0 = unknown
static PangoLayout *g_pLayout = NULL; //cached, recreated on style-set
static gdouble g_dLastScroll = -1;
static int g_nLastAllocW = -1;
static int g_nLastAllocH = -1;

#define LN_MIN_DIGITS	4	//stable margin width for most nodes
#define LN_PAD_LEFT	3
#define LN_PAD_RIGHT	5	//gap between number and text (incl. separator)

//blend two theme colors: nPct percent of the first one
static GdkColor BlendColor(const GdkColor& a, const GdkColor& b, int nPct)
{
	GdkColor c;
	c.pixel = 0;
	c.red   = (guint16)((a.red   * nPct + b.red   * (100 - nPct)) / 100);
	c.green = (guint16)((a.green * nPct + b.green * (100 - nPct)) / 100);
	c.blue  = (guint16)((a.blue  * nPct + b.blue  * (100 - nPct)) / 100);
	return c;
}

static int MeasureDigitWidth()
{
	if(g_nDigitWidth > 0)
		return g_nDigitWidth;
	int nWidth = 0;
	if(g_pTextView){
		PangoLayout *layout = gtk_widget_create_pango_layout(g_pTextView, "8");
		if(layout){
			pango_layout_get_pixel_size(layout, &nWidth, NULL);
			g_object_unref(G_OBJECT(layout));
		}
	}
	if(nWidth <= 0)
		nWidth = 8;	//fallback, corrected on style-set
	else
		g_nDigitWidth = nWidth;
	return nWidth;
}

//margin width follows the number of digits of the last line,
//with a minimum so the text does not jump around in small nodes
static void UpdateMarginWidth()
{
	if(!g_pTextView || !g_bEnabled)
		return;
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(g_pTextView));
	int nLines = gtk_text_buffer_get_line_count(buffer);
	int nDigits = 1;
	while(nLines >= 10){
		nLines /= 10;
		nDigits++;
	}
	if(nDigits < LN_MIN_DIGITS)
		nDigits = LN_MIN_DIGITS;
	int nWidth = nDigits * MeasureDigitWidth() + LN_PAD_LEFT + LN_PAD_RIGHT;
	if(gtk_text_view_get_border_window_size(GTK_TEXT_VIEW(g_pTextView),
			GTK_TEXT_WINDOW_LEFT) != nWidth)
		gtk_text_view_set_border_window_size(GTK_TEXT_VIEW(g_pTextView),
			GTK_TEXT_WINDOW_LEFT, nWidth);
}

static void QueueMarginDraw()
{
	if(!g_pTextView || !g_bEnabled)
		return;
	GdkWindow *window = gtk_text_view_get_window(GTK_TEXT_VIEW(g_pTextView),
		GTK_TEXT_WINDOW_LEFT);
	if(window)
		gdk_window_invalidate_rect(window, NULL, FALSE);
}

static gboolean OnExpose(GtkWidget *widget, GdkEventExpose *event, gpointer)
{
	if(!g_bEnabled || !g_pTextView)
		return FALSE;
	GdkWindow *window = gtk_text_view_get_window(GTK_TEXT_VIEW(g_pTextView),
		GTK_TEXT_WINDOW_LEFT);
	if(!window || event->window != window)
		return FALSE;	//not our margin, let the text view draw itself

	int nWidth = gtk_text_view_get_border_window_size(
		GTK_TEXT_VIEW(g_pTextView), GTK_TEXT_WINDOW_LEFT);
	if(nWidth <= 0)
		return FALSE;

	bool bEditable = gtk_text_view_get_editable(GTK_TEXT_VIEW(g_pTextView)) > 0;
	GtkStateType state = bEditable ? GTK_STATE_NORMAL : GTK_STATE_INSENSITIVE;
	GtkStyle *style = widget->style;

	cairo_t *cr = gdk_cairo_create(window);
	cairo_rectangle(cr, event->area.x, event->area.y,
		event->area.width, event->area.height);
	cairo_clip(cr);
	//background and separator from the theme (custom text/background
	//colors set with modify_text/modify_base show up in the style)
	GdkColor bg = style->base[state];
	cairo_set_source_rgb(cr, bg.red / 65535.0, bg.green / 65535.0,
		bg.blue / 65535.0);
	cairo_paint(cr);
	GdkColor sep = style->mid[state];
	cairo_set_source_rgb(cr, sep.red / 65535.0, sep.green / 65535.0,
		sep.blue / 65535.0);
	cairo_set_line_width(cr, 1.0);
	cairo_move_to(cr, nWidth - 0.5, event->area.y);
	cairo_line_to(cr, nWidth - 0.5, event->area.y + event->area.height);
	cairo_stroke(cr);

	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(g_pTextView));
	//no node selected: empty, non-editable buffer under the gray
	//info overlay, do not paint a lone "1" next to it
	if(bEditable || gtk_text_buffer_get_char_count(buffer) > 0){
		//number color: theme text color softened towards the
		//background, readable in light and dark themes alike
		GdkColor color = BlendColor(style->text[state], style->base[state], 55);
		cairo_set_source_rgb(cr, color.red / 65535.0,
			color.green / 65535.0, color.blue / 65535.0);

		GdkRectangle rect;
		gtk_text_view_get_visible_rect(GTK_TEXT_VIEW(g_pTextView), &rect);
		if(rect.height > 0){
			if(!g_pLayout)
				g_pLayout = gtk_widget_create_pango_layout(widget, NULL);
			PangoLayout *layout = g_pLayout;
			if(layout)
				pango_cairo_update_layout(cr, layout);
			//start at the exposed area, not just the visible
			//rectangle: a partial expose (cursor blink, small
			//scroll) then only walks the lines it repaints
			int nStartY = rect.y + event->area.y;
			if(nStartY < rect.y)
				nStartY = rect.y;
			GtkTextIter iter;
			gtk_text_view_get_line_at_y(GTK_TEXT_VIEW(g_pTextView),
				&iter, nStartY, NULL);
			int nBottom = rect.y + rect.height;
			while(layout){
				int nY = 0, nHeight = 0;
				gtk_text_view_get_line_yrange(GTK_TEXT_VIEW(g_pTextView),
					&iter, &nY, &nHeight);
				if(nY >= nBottom)
					break;
				int nWinY = 0;
				gtk_text_view_buffer_to_window_coords(
					GTK_TEXT_VIEW(g_pTextView), GTK_TEXT_WINDOW_LEFT,
					0, nY, NULL, &nWinY);
				if(nWinY >= event->area.y + event->area.height)
					break;	//below the exposed area
				//height of the first display row of this paragraph
				//(a wrapped paragraph is taller, its number still
				//belongs to the first row only)
				GdkRectangle loc;
				gtk_text_view_get_iter_location(GTK_TEXT_VIEW(g_pTextView),
					&iter, &loc);
				if(nWinY + loc.height > event->area.y &&
				   nWinY < event->area.y + event->area.height){
					char szNum[16];
					snprintf(szNum, sizeof(szNum), "%d",
						gtk_text_iter_get_line(&iter) + 1);
					pango_layout_set_text(layout, szNum, -1);
					int nTextW = 0, nTextH = 0;
					pango_layout_get_pixel_size(layout, &nTextW, &nTextH);
					int nOffY = (loc.height - nTextH) / 2;
					if(nOffY < 0)
						nOffY = 0;
					if(nOffY > 3)
						nOffY = 3;	//tall row (picture): align to top
					cairo_move_to(cr, nWidth - LN_PAD_RIGHT - nTextW,
						nWinY + nOffY);
					pango_cairo_show_layout(cr, layout);
				}
				if(!gtk_text_iter_forward_line(&iter))
					break;
			}
			//layout stays cached in g_pLayout
		}
	}
	cairo_destroy(cr);
	return FALSE;	//propagate, like the existing expose handlers
}

static void OnBufferChanged(GtkTextBuffer *, gpointer)
{
	//line count may have crossed a digit boundary (margin width),
	//and the numbers below the edit may have shifted
	UpdateMarginWidth();
	QueueMarginDraw();
}

static void OnScroll(GtkAdjustment *adj, gpointer)
{
	gdouble dValue = adj->value;
	if(dValue == g_dLastScroll)
		return; //layout settling repeats the same value;
		        //invalidating the whole gutter each time forced
		        //synchronous layout validation in the expose
	g_dLastScroll = dValue;
	QueueMarginDraw();
}

static void OnSizeAllocate(GtkWidget *, GtkAllocation *alloc, gpointer)
{
	if(!alloc || (alloc->width == g_nLastAllocW &&
	              alloc->height == g_nLastAllocH))
		return;
	g_nLastAllocW = alloc->width;
	g_nLastAllocH = alloc->height;
	//wrap points and line heights may have changed
	QueueMarginDraw();
}

static void OnStyleSet(GtkWidget *, GtkStyle *, gpointer)
{
	g_nDigitWidth = 0;	//font may have changed, measure again
	if(g_pLayout){ g_object_unref(G_OBJECT(g_pLayout)); g_pLayout = NULL; }
	UpdateMarginWidth();
	QueueMarginDraw();
}

static void OnWrapModeChanged(GObject *, GParamSpec *, gpointer)
{
	QueueMarginDraw();
}

void linenumbers_init(GtkWidget *textview)
{
	if(!textview || g_pTextView)
		return;
	g_pTextView = textview;
	//after the default handler, so the margin background the
	//text view paints does not cover the numbers
	g_signal_connect_after(G_OBJECT(textview), "expose-event",
		G_CALLBACK(OnExpose), NULL);
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(textview));
	g_signal_connect(buffer, "changed", G_CALLBACK(OnBufferChanged), NULL);
	g_signal_connect(textview, "size-allocate", G_CALLBACK(OnSizeAllocate), NULL);
	g_signal_connect(textview, "style-set", G_CALLBACK(OnStyleSet), NULL);
	g_signal_connect(textview, "notify::wrap-mode",
		G_CALLBACK(OnWrapModeChanged), NULL);
	GtkWidget *parent = gtk_widget_get_parent(textview);
	if(parent && GTK_IS_SCROLLED_WINDOW(parent)){
		GtkAdjustment *vadj = gtk_scrolled_window_get_vadjustment(
			GTK_SCROLLED_WINDOW(parent));
		if(vadj)
			g_signal_connect(vadj, "value-changed",
				G_CALLBACK(OnScroll), NULL);
	}
}

void linenumbers_set_enabled(bool bEnable)
{
	if(!g_pTextView || bEnable == g_bEnabled)
		return;
	g_bEnabled = bEnable;
	if(bEnable){
		UpdateMarginWidth();
	}
	else{
		//border window gone, text back at its original position
		gtk_text_view_set_border_window_size(GTK_TEXT_VIEW(g_pTextView),
			GTK_TEXT_WINDOW_LEFT, 0);
	}
	gtk_widget_queue_draw(g_pTextView);
}

bool linenumbers_is_enabled()
{
	return g_bEnabled;
}
