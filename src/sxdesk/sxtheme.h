/*
 * sxtheme.h - the colour scheme's colours for programs that draw their
 * own dialog title bars and selected items (Files, Store, Backup, Print,
 * the Text Editor, ...), so they match the window frames. Settings picks
 * the scheme and the desktop gives it to the display server (sxconf.h);
 * theme_load() asks the server once, after GrOpen. Without it the
 * colours are the standard scheme's.
 *
 *	fill(C_CAP), text(C_CAPTEXT)	a dialog's own title bar
 *	fill(C_SEL), text(C_SELTEXT)	a selected menu item or list row
 */
#ifndef SXTHEME_H
#define SXTHEME_H

static GR_COLOR th_col[4] = {
	GR_RGB(0, 0, 128), GR_RGB(255, 255, 255),
	GR_RGB(0, 0, 128), GR_RGB(255, 255, 255),
};

#define C_CAP		th_col[0]
#define C_CAPTEXT	th_col[1]
#define C_SEL		th_col[2]
#define C_SELTEXT	th_col[3]

static __attribute__((unused)) void theme_load(void)
{
	th_col[0] = GrGetSysColor(GR_COLOR_ACTIVECAPTION);
	th_col[1] = GrGetSysColor(GR_COLOR_ACTIVECAPTIONTEXT);
	th_col[2] = GrGetSysColor(GR_COLOR_HIGHLIGHT);
	th_col[3] = GrGetSysColor(GR_COLOR_HIGHLIGHTTEXT);
}

#endif
