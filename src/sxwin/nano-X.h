/*
 * nano-X.h: the programming interface of sxwin, the SX-Linux display
 * server. It is the part of Microwindows' Nano-X interface that the
 * SX-ELKS programs use, with the same names, numbers and structures, so
 * those programs build against it with few changes. Calls that sxwin
 * doesn't have are left out on purpose: a program that uses one fails to
 * build instead of doing nothing.
 *
 * Programs link with libnano-X.a (lib.c), which talks to the server over
 * the Unix socket /tmp/.sxwin (proto.h).
 *
 * Differences from Nano-X that a program can notice:
 * - Windows keep their contents. A window gets one EXPOSURE event when it
 *   is first shown (and after GrClearWindow/GrClearArea with exposure, a
 *   resize, or when a child window that covered it goes away), never
 *   because another window moved over it.
 * - GrCopyArea copies the window's own contents, never other windows.
 * - SxScreenShot() writes the screen to a PPM file (for tests).
 * - SxPaintSync() is GrSync that paints what is waiting first, and
 *   SxMerge() turns writing equal planes in one pass on or off, and
 *   SxServerStats() gives the server's time painting and handling
 *   requests (sxwtest bench).
 * - SxFrame() and SxFrameWait(): a program that draws without a break
 *   says where one picture ends and the next begins (see lib.c).
 * - SxWindowSerial() is another number once any window was opened,
 *   closed, moved, raised, renamed or given the focus (the taskbar).
 * - SxTitleFont(1) draws title bars in the large bold SystemBold font
 *   (Settings), SxTitleFont(0) in System, drawn twice (bold).
 * - SxFullDrag(1) makes a title-bar drag move the whole window,
 *   SxFullDrag(0) an outline (Settings).
 * - SxClip...(): the clipboard, for text, pictures and files (clip.c).
 * - SxTrackMouse() follows a drag that began in a window, and SxKeyMods()
 *   says whether Shift, Ctrl or Alt was down at the last key or click.
 * - Fonts: "System", "SystemFixed", "SystemBold" (14x16) and "Fixed8x16"
 *   (the PC's text font) for GrCreateFontEx.
 *
 * Constants and structures come from Microwindows (MPL/GPL). Copyright
 * 2026 the SX-Linux authors. GPL v2.
 */
#ifndef SXWIN_NANO_X_H
#define SXWIN_NANO_X_H

#include <stdint.h>
#include <sys/select.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- basic types ---- */

typedef int		GR_COORD;
typedef int		GR_SIZE;
typedef uint32_t	GR_COLOR;	/* 0xAABBGGRR */
typedef uint32_t	GR_PIXELVAL;
typedef GR_COLOR		MWCOLORVAL;	/* Microwindows' name for a colour */
typedef unsigned short	GR_BITMAP;	/* 16 pixels, leftmost in bit 15 */
typedef unsigned char	GR_CHAR;
typedef uint32_t	GR_TEXTFLAGS;
typedef unsigned short	GR_KEY;
typedef unsigned short	GR_SCANCODE;
typedef unsigned int	GR_KEYMOD;
typedef uint32_t	GR_TIMEOUT;
typedef int		GR_COUNT;
typedef unsigned char	GR_CHAR_WIDTH;
typedef unsigned int	GR_ID;
typedef GR_ID		GR_DRAW_ID;
typedef GR_DRAW_ID	GR_WINDOW_ID;
typedef GR_ID		GR_GC_ID;
typedef GR_ID		GR_REGION_ID;
typedef GR_ID		GR_FONT_ID;
typedef GR_ID		GR_TIMER_ID;
typedef GR_ID		GR_CURSOR_ID;
typedef unsigned short	GR_BOOL;
typedef int		GR_ERROR;
typedef int		GR_EVENT_TYPE;
typedef int		GR_UPDATE_TYPE;
typedef uint32_t	GR_EVENT_MASK;
typedef uint32_t	GR_WM_PROPS;
typedef unsigned int	GR_BUTTON;

typedef struct {
	GR_COORD x;
	GR_COORD y;
} GR_POINT;

typedef struct {
	GR_COORD x;
	GR_COORD y;
	GR_SIZE width;
	GR_SIZE height;
} GR_RECT;

#define GR_FALSE		0
#define GR_TRUE			1

/* the server's socket; SXWIN_SOCKET in the environment moves it */
#define GR_NAMED_SOCKET	"/tmp/.sxwin"

#define GR_ROOT_WINDOW_ID	((GR_WINDOW_ID) 1)

/* colours: 0xAABBGGRR; sxwin shows the nearest of the 16 VGA colours */
#define GR_ARGB(a, r, g, b)	((GR_COLOR)(((unsigned char)(r)) | \
				(((uint32_t)(unsigned char)(g)) << 8) | \
				(((uint32_t)(unsigned char)(b)) << 16) | \
				(((uint32_t)(unsigned char)(a)) << 24)))
#define GR_RGB(r, g, b)		GR_ARGB(255, (r), (g), (b))
#define GR_NOCOLOR		0x01000000L
#define MWRGB(r, g, b)		GR_RGB((r), (g), (b))

#ifdef MWINCLUDECOLORS
/* Microwindows' names for the 16 VGA colours (mwtypes.h) */
#define BLACK		MWRGB(0, 0, 0)
#define BLUE		MWRGB(0, 0, 128)
#define GREEN		MWRGB(0, 128, 0)
#define CYAN		MWRGB(0, 128, 128)
#define RED		MWRGB(128, 0, 0)
#define MAGENTA		MWRGB(128, 0, 128)
#define BROWN		MWRGB(128, 128, 0)
#define LTGRAY		MWRGB(192, 192, 192)
#define GRAY		MWRGB(128, 128, 128)
#define LTBLUE		MWRGB(0, 0, 255)
#define LTGREEN		MWRGB(0, 255, 0)
#define LTCYAN		MWRGB(0, 255, 255)
#define LTRED		MWRGB(255, 0, 0)
#define LTMAGENTA	MWRGB(255, 0, 255)
#define YELLOW		MWRGB(255, 255, 0)
#define WHITE		MWRGB(255, 255, 255)
#endif

/* GrArea's pixels: one byte each, the 16 colour numbers (common.h) */
#define MWPF_PALETTE		1

/* GrCopyArea's op: only a plain copy */
#define MWROP_COPY		0

/* drawing modes */
#define GR_MODE_COPY		0
#define GR_MODE_XOR		1
#define GR_MODE_OR		2
#define GR_MODE_AND		3
#define GR_MODE_DRAWMASK	0x00FF
#define GR_MODE_EXCLUDECHILDREN	0x0100

/* fonts */
#define GR_FONT_SYSTEM_VAR	"System"	/* Free Sans Serif 11x13 */
#define GR_FONT_SYSTEM_FIXED	"SystemFixed"	/* X 6x13 */
#define GR_FONT_GUI_VAR		"System"
#define GR_FONT_OEM_FIXED	"SystemFixed"

/* text flags */
#define GR_TFASCII		0x00000000L
#define GR_TFUTF8		0x00000001L
#define GR_TFPACKMASK		0x00000007L
#define GR_TFTOP		0x01000000L
#define GR_TFBASELINE		0x02000000L
#define GR_TFBOTTOM		0x04000000L
#define GR_TFBOLD		0x40000000L

/* mouse buttons */
#define GR_BUTTON_L		0x01
#define GR_BUTTON_R		0x02
#define GR_BUTTON_M		0x10
#define GR_BUTTON_SCROLLUP	0x20
#define GR_BUTTON_SCROLLDN	0x40
#define GR_BUTTON_ANY		(GR_BUTTON_L | GR_BUTTON_M | GR_BUTTON_R)

/* window manager properties */
#define GR_WM_PROPS_NOBACKGROUND 0x00000001L
#define GR_WM_PROPS_NOFOCUS	0x00000002L
#define GR_WM_PROPS_NOMOVE	0x00000004L
#define GR_WM_PROPS_NORAISE	0x00000008L
#define GR_WM_PROPS_NODECORATE	0x00000010L
#define GR_WM_PROPS_NOAUTOMOVE	0x00000020L
#define GR_WM_PROPS_NOAUTORESIZE 0x00000040L
#define GR_WM_PROPS_NORESIZE	0x00000080L
#define GR_WM_PROPS_APPWINDOW	0x00000000L
#define GR_WM_PROPS_APPMASK	0xF0000000L
#define GR_WM_PROPS_BORDER	0x80000000L
#define GR_WM_PROPS_APPFRAME	0x40000000L
#define GR_WM_PROPS_CAPTION	0x20000000L
#define GR_WM_PROPS_CLOSEBOX	0x10000000L
#define GR_WM_PROPS_MAXIMIZE	0x08000000L
/*
 * sxwin only. POPUP: a menu, a drop-down list, a tip: no frame, and the
 * desktop isn't told about it (it looks at every window again after a
 * change). OWNED: a dialog (SxSetOwner), which has no taskbar button.
 */
#define SX_WM_PROPS_POPUP	(0x00000100L | GR_WM_PROPS_NODECORATE)
#define SX_WM_PROPS_OWNED	0x00000200L
#define SX_WM_PROPS_FULL	0x00000400L	/* it covers the screen (SxFullScreen) */

#define GR_WM_FLAGS_PROPS	0x0001
#define GR_WM_FLAGS_TITLE	0x0002
#define GR_WM_FLAGS_BACKGROUND	0x0004
#define GR_WM_FLAGS_BORDERSIZE	0x0008
#define GR_WM_FLAGS_BORDERCOLOR	0x0010

typedef struct {
	GR_WM_PROPS flags;	/* which fields GrSetWMProperties sets */
	GR_WM_PROPS props;
	char *title;		/* GrGetWMProperties: malloc'd, free it */
	GR_COLOR background;
	GR_SIZE bordersize;
	GR_COLOR bordercolor;
} GR_WM_PROPERTIES;

typedef struct {
	GR_WINDOW_ID wid;	/* 0 if there is no such window */
	GR_WINDOW_ID parent;
	GR_WINDOW_ID child;	/* first (top) child, or 0 */
	GR_WINDOW_ID sibling;	/* next sibling below, or 0 */
	GR_BOOL inputonly;
	GR_BOOL mapped;
	GR_BOOL realized;	/* mapped and all its parents mapped */
	GR_COORD x;		/* relative to the parent */
	GR_COORD y;
	GR_SIZE width;
	GR_SIZE height;
	GR_SIZE bordersize;
	GR_COLOR bordercolor;
	GR_COLOR background;
	GR_EVENT_MASK eventmask; /* this program's mask */
	GR_WM_PROPS props;
	GR_CURSOR_ID cursor;
	int processid;		/* owner's pid */
	uint32_t bufsize;
} GR_WINDOW_INFO;

typedef struct {
	GR_GC_ID gcid;
	int mode;
	GR_REGION_ID region;
	GR_SIZE xoff;
	GR_SIZE yoff;
	GR_FONT_ID font;
	GR_COLOR foreground;
	GR_COLOR background;
	GR_BOOL fgispixelval;
	GR_BOOL bgispixelval;
	GR_BOOL usebackground;
	GR_BOOL exposure;
} GR_GC_INFO;

typedef struct {
	GR_COORD rows;		/* 480 */
	GR_COORD cols;		/* 640 */
	int xdpcm;
	int ydpcm;
	int planes;
	int bpp;
	int data_format;
	uint32_t ncolors;
	int fonts;
	int buttons;
	GR_KEYMOD modifiers;
	int pixtype;
	int portrait;
	int size;
	uint32_t rmask, gmask, bmask, amask;
	GR_COORD xpos;		/* where the pointer is */
	GR_COORD ypos;
	int vs_width;
	int vs_height;
	int ws_width;
	int ws_height;
} GR_SCREEN_INFO;

typedef struct {
	int maxwidth;
	int height;
	int baseline;
	int descent;
	int maxascent;
	int maxdescent;
	int linespacing;
	int firstchar;
	int lastchar;
	GR_BOOL fixed;
	unsigned char widths[256];
} GR_FONT_INFO;

/* ---- events ---- */

#define GR_EVENT_TYPE_ERROR		(-1)
#define GR_EVENT_TYPE_NONE		0
#define GR_EVENT_TYPE_EXPOSURE		1
#define GR_EVENT_TYPE_BUTTON_DOWN	2
#define GR_EVENT_TYPE_BUTTON_UP		3
#define GR_EVENT_TYPE_MOUSE_ENTER	4
#define GR_EVENT_TYPE_MOUSE_EXIT	5
#define GR_EVENT_TYPE_MOUSE_MOTION	6
#define GR_EVENT_TYPE_MOUSE_POSITION	7
#define GR_EVENT_TYPE_KEY_DOWN		8
#define GR_EVENT_TYPE_KEY_UP		9
#define GR_EVENT_TYPE_FOCUS_IN		10
#define GR_EVENT_TYPE_FOCUS_OUT		11
#define GR_EVENT_TYPE_FDINPUT		12
#define GR_EVENT_TYPE_UPDATE		13
#define GR_EVENT_TYPE_CHLD_UPDATE	14
#define GR_EVENT_TYPE_CLOSE_REQ		15
#define GR_EVENT_TYPE_TIMEOUT		16
#define GR_EVENT_TYPE_TIMER		21

#define GR_EVENTMASK(n)			(((GR_EVENT_MASK) 1) << (n))
#define GR_EVENT_MASK_NONE		GR_EVENTMASK(GR_EVENT_TYPE_NONE)
#define GR_EVENT_MASK_EXPOSURE		GR_EVENTMASK(GR_EVENT_TYPE_EXPOSURE)
#define GR_EVENT_MASK_BUTTON_DOWN	GR_EVENTMASK(GR_EVENT_TYPE_BUTTON_DOWN)
#define GR_EVENT_MASK_BUTTON_UP		GR_EVENTMASK(GR_EVENT_TYPE_BUTTON_UP)
#define GR_EVENT_MASK_MOUSE_ENTER	GR_EVENTMASK(GR_EVENT_TYPE_MOUSE_ENTER)
#define GR_EVENT_MASK_MOUSE_EXIT	GR_EVENTMASK(GR_EVENT_TYPE_MOUSE_EXIT)
#define GR_EVENT_MASK_MOUSE_MOTION	GR_EVENTMASK(GR_EVENT_TYPE_MOUSE_MOTION)
#define GR_EVENT_MASK_MOUSE_POSITION	GR_EVENTMASK(GR_EVENT_TYPE_MOUSE_POSITION)
#define GR_EVENT_MASK_KEY_DOWN		GR_EVENTMASK(GR_EVENT_TYPE_KEY_DOWN)
#define GR_EVENT_MASK_KEY_UP		GR_EVENTMASK(GR_EVENT_TYPE_KEY_UP)
#define GR_EVENT_MASK_FOCUS_IN		GR_EVENTMASK(GR_EVENT_TYPE_FOCUS_IN)
#define GR_EVENT_MASK_FOCUS_OUT		GR_EVENTMASK(GR_EVENT_TYPE_FOCUS_OUT)
#define GR_EVENT_MASK_FDINPUT		GR_EVENTMASK(GR_EVENT_TYPE_FDINPUT)
#define GR_EVENT_MASK_UPDATE		GR_EVENTMASK(GR_EVENT_TYPE_UPDATE)
#define GR_EVENT_MASK_CHLD_UPDATE	GR_EVENTMASK(GR_EVENT_TYPE_CHLD_UPDATE)
#define GR_EVENT_MASK_CLOSE_REQ		GR_EVENTMASK(GR_EVENT_TYPE_CLOSE_REQ)
#define GR_EVENT_MASK_TIMEOUT		GR_EVENTMASK(GR_EVENT_TYPE_TIMEOUT)
#define GR_EVENT_MASK_TIMER		GR_EVENTMASK(GR_EVENT_TYPE_TIMER)
/*
 * SX-ELKS addition: the wheel comes as a BUTTON_DOWN with
 * GR_BUTTON_SCROLLUP/DN in changebuttons (no BUTTON_UP follows), and only
 * to windows that also select this, so older programs don't take a turn
 * of the wheel for a click.
 */
#define GR_EVENT_MASK_WHEEL		0x40000000L
#define GR_EVENT_MASK_ALL		((GR_EVENT_MASK) -1L)

#define GR_UPDATE_MAP		1
#define GR_UPDATE_UNMAP		2
#define GR_UPDATE_MOVE		3
#define GR_UPDATE_SIZE		4
#define GR_UPDATE_UNMAPTEMP	5
#define GR_UPDATE_ACTIVATE	6
#define GR_UPDATE_DESTROY	7
#define GR_UPDATE_REPARENT	8

#define GR_TIMEOUT_BLOCK	((GR_TIMEOUT) 0)
#define GR_TIMEOUT_POLL		((GR_TIMEOUT) -1)

typedef struct {
	GR_EVENT_TYPE type;
	char name[26];
	GR_ERROR code;
	GR_ID id;
} GR_EVENT_ERROR;

typedef struct {
	GR_EVENT_TYPE type;
	GR_WINDOW_ID wid;	/* window the event is for */
	GR_WINDOW_ID subwid;	/* window the pointer is in */
	GR_COORD rootx;
	GR_COORD rooty;
	GR_COORD x;		/* relative to wid */
	GR_COORD y;
	GR_BUTTON buttons;
	GR_BUTTON changebuttons;
	GR_KEYMOD modifiers;
	GR_TIMEOUT time;
} GR_EVENT_BUTTON;

typedef struct {
	GR_EVENT_TYPE type;
	GR_WINDOW_ID wid;
	GR_WINDOW_ID subwid;
	GR_COORD rootx;
	GR_COORD rooty;
	GR_COORD x;
	GR_COORD y;
	GR_BUTTON buttons;
	GR_KEYMOD modifiers;
	GR_KEY ch;
	GR_SCANCODE scancode;
	GR_BOOL hotkey;
	GR_TIMEOUT time;
} GR_EVENT_KEYSTROKE;

typedef struct {
	GR_EVENT_TYPE type;
	GR_WINDOW_ID wid;
	GR_COORD x;
	GR_COORD y;
	GR_SIZE width;
	GR_SIZE height;
} GR_EVENT_EXPOSURE;

typedef struct {
	GR_EVENT_TYPE type;
	GR_WINDOW_ID wid;
	GR_WINDOW_ID otherid;
	GR_COORD rootx;
	GR_COORD rooty;
	GR_COORD x;
	GR_COORD y;
} GR_EVENT_GENERAL;

typedef struct {
	GR_EVENT_TYPE type;
	GR_WINDOW_ID wid;
	GR_WINDOW_ID subwid;
	GR_COORD rootx;
	GR_COORD rooty;
	GR_COORD x;
	GR_COORD y;
	GR_BUTTON buttons;
	GR_KEYMOD modifiers;
} GR_EVENT_MOUSE;

typedef struct {
	GR_EVENT_TYPE type;
	int fd;
} GR_EVENT_FDINPUT;

typedef struct {
	GR_EVENT_TYPE type;
	GR_WINDOW_ID wid;	/* the window that selected the event */
	GR_WINDOW_ID subwid;	/* the window that changed */
	GR_COORD x;
	GR_COORD y;
	GR_SIZE width;
	GR_SIZE height;
	GR_UPDATE_TYPE utype;
} GR_EVENT_UPDATE;

typedef struct {
	GR_EVENT_TYPE type;
	GR_WINDOW_ID wid;
	GR_TIMER_ID tid;
} GR_EVENT_TIMER;

typedef union {
	GR_EVENT_TYPE type;
	GR_EVENT_ERROR error;
	GR_EVENT_GENERAL general;
	GR_EVENT_BUTTON button;
	GR_EVENT_KEYSTROKE keystroke;
	GR_EVENT_EXPOSURE exposure;
	GR_EVENT_MOUSE mouse;
	GR_EVENT_FDINPUT fdinput;
	GR_EVENT_UPDATE update;
	GR_EVENT_TIMER timer;
} GR_EVENT;

typedef void (*GR_FNCALLBACKEVENT)(GR_EVENT *);

#define GR_BITMAP_SIZE(width, height)	((height) * (((width) + 15) / 16))

/* key grabs */
#define GR_GRAB_HOTKEY_EXCLUSIVE	0
#define GR_GRAB_HOTKEY			1
#define GR_GRAB_EXCLUSIVE		2
#define GR_GRAB_EXCLUSIVE_MOUSE		3

/* system colours (GrGetSysColor / GrSetSysColor) */
#define GR_COLOR_DESKTOP		0
#define GR_COLOR_ACTIVECAPTION		1
#define GR_COLOR_ACTIVECAPTIONTEXT	2
#define GR_COLOR_INACTIVECAPTION	3
#define GR_COLOR_INACTIVECAPTIONTEXT	4
#define GR_COLOR_3DFRAME		5
#define GR_COLOR_BTNSHADOW		6
#define GR_COLOR_3DLIGHT		7
#define GR_COLOR_BTNHIGHLIGHT		8
#define GR_COLOR_APPWINDOW		9
#define GR_COLOR_APPTEXT		10
#define GR_COLOR_BTNFACE		11
#define GR_COLOR_BTNTEXT		12
#define GR_COLOR_WINDOW			13
#define GR_COLOR_WINDOWTEXT		14
#define GR_COLOR_HIGHLIGHT		15
#define GR_COLOR_HIGHLIGHTTEXT		16
#define GR_COLOR_GRAYTEXT		17
#define GR_COLOR_MENUTEXT		18
#define GR_COLOR_MENU			19
#define GR_COLOR_WINDOWFRAME		20
#define GR_COLOR_WINDOWFRAMELT		21
#define MAXSYSCOLORS			22

/* key values (GR_EVENT_KEYSTROKE.ch): ASCII, or one of these */
#define MWKEY_UNKNOWN		0
#define MWKEY_BACKSPACE		8
#define MWKEY_TAB		9
#define MWKEY_ENTER		13
#define MWKEY_ESCAPE		27
#define MWKEY_NONASCII_MASK	0xFF00
#define MWKEY_FIRST		0xF800
#define MWKEY_LEFT		0xF800
#define MWKEY_RIGHT		0xF801
#define MWKEY_UP		0xF802
#define MWKEY_DOWN		0xF803
#define MWKEY_INSERT		0xF804
#define MWKEY_DELETE		0xF805
#define MWKEY_HOME		0xF806
#define MWKEY_END		0xF807
#define MWKEY_PAGEUP		0xF808
#define MWKEY_PAGEDOWN		0xF809
#define MWKEY_KP0		0xF80A
#define MWKEY_KP1		0xF80B
#define MWKEY_KP2		0xF80C
#define MWKEY_KP3		0xF80D
#define MWKEY_KP4		0xF80E
#define MWKEY_KP5		0xF80F
#define MWKEY_KP6		0xF810
#define MWKEY_KP7		0xF811
#define MWKEY_KP8		0xF812
#define MWKEY_KP9		0xF813
#define MWKEY_KP_PERIOD		0xF814
#define MWKEY_KP_DIVIDE		0xF815
#define MWKEY_KP_MULTIPLY	0xF816
#define MWKEY_KP_MINUS		0xF817
#define MWKEY_KP_PLUS		0xF818
#define MWKEY_KP_ENTER		0xF819
#define MWKEY_KP_EQUALS		0xF81A
#define MWKEY_F1		0xF81B
#define MWKEY_F2		0xF81C
#define MWKEY_F3		0xF81D
#define MWKEY_F4		0xF81E
#define MWKEY_F5		0xF81F
#define MWKEY_F6		0xF820
#define MWKEY_F7		0xF821
#define MWKEY_F8		0xF822
#define MWKEY_F9		0xF823
#define MWKEY_F10		0xF824
#define MWKEY_F11		0xF825
#define MWKEY_F12		0xF827
#define MWKEY_NUMLOCK		0xF828
#define MWKEY_CAPSLOCK		0xF829
#define MWKEY_SCROLLOCK		0xF82A
#define MWKEY_LSHIFT		0xF82B
#define MWKEY_RSHIFT		0xF82C
#define MWKEY_LCTRL		0xF82D
#define MWKEY_RCTRL		0xF82E
#define MWKEY_LALT		0xF82F
#define MWKEY_RALT		0xF830
#define MWKEY_LMETA		0xF831	/* Windows key; Ctrl+Esc on the Book386 */
#define MWKEY_RMETA		0xF832
#define MWKEY_ALTGR		0xF833
#define MWKEY_PRINT		0xF834
#define MWKEY_SYSREQ		0xF835
#define MWKEY_PAUSE		0xF836
#define MWKEY_BREAK		0xF837
#define MWKEY_QUIT		0xF838
#define MWKEY_MENU		0xF839
#define MWKEY_REDRAW		0xF83A

#define MWKMOD_NONE		0x0000
#define MWKMOD_LSHIFT		0x0001
#define MWKMOD_RSHIFT		0x0002
#define MWKMOD_LCTRL		0x0040
#define MWKMOD_RCTRL		0x0080
#define MWKMOD_LALT		0x0100
#define MWKMOD_RALT		0x0200
#define MWKMOD_LMETA		0x0400
#define MWKMOD_RMETA		0x0800
#define MWKMOD_NUM		0x1000
#define MWKMOD_CAPS		0x2000
#define MWKMOD_ALTGR		0x4000
#define MWKMOD_SCR		0x8000
#define MWKMOD_CTRL		(MWKMOD_LCTRL | MWKMOD_RCTRL)
#define MWKMOD_SHIFT		(MWKMOD_LSHIFT | MWKMOD_RSHIFT)
#define MWKMOD_ALT		(MWKMOD_LALT | MWKMOD_RALT)
#define MWKMOD_META		(MWKMOD_LMETA | MWKMOD_RMETA)

/* ---- calls ---- */

int		GrOpen(void);
void		GrClose(void);
void		GrFlush(void);
void		GrSync(void);
void		GrDelay(GR_TIMEOUT msecs);
void		GrBell(void);
void		GrGetScreenInfo(GR_SCREEN_INFO *sip);
GR_COLOR	GrGetSysColor(int index);
void		GrSetSysColor(int index, GR_COLOR color);

GR_WINDOW_ID	GrNewWindow(GR_WINDOW_ID parent, GR_COORD x, GR_COORD y,
			GR_SIZE width, GR_SIZE height, GR_SIZE bordersize,
			GR_COLOR background, GR_COLOR bordercolor);
GR_WINDOW_ID	GrNewWindowEx(GR_WM_PROPS props, const char *title,
			GR_WINDOW_ID parent, GR_COORD x, GR_COORD y,
			GR_SIZE width, GR_SIZE height, GR_COLOR background);
GR_WINDOW_ID	GrNewInputWindow(GR_WINDOW_ID parent, GR_COORD x, GR_COORD y,
			GR_SIZE width, GR_SIZE height);
void		GrDestroyWindow(GR_WINDOW_ID wid);
void		GrMapWindow(GR_WINDOW_ID wid);
void		GrUnmapWindow(GR_WINDOW_ID wid);
void		GrRaiseWindow(GR_WINDOW_ID wid);
void		GrLowerWindow(GR_WINDOW_ID wid);
void		GrMoveWindow(GR_WINDOW_ID wid, GR_COORD x, GR_COORD y);
void		GrResizeWindow(GR_WINDOW_ID wid, GR_SIZE width, GR_SIZE height);
void		GrReparentWindow(GR_WINDOW_ID wid, GR_WINDOW_ID pwid,
			GR_COORD x, GR_COORD y);
void		GrGetWindowInfo(GR_WINDOW_ID wid, GR_WINDOW_INFO *infoptr);
void		GrSetWMProperties(GR_WINDOW_ID wid, GR_WM_PROPERTIES *props);
void		GrGetWMProperties(GR_WINDOW_ID wid, GR_WM_PROPERTIES *props);
void		GrSetWindowTitle(GR_WINDOW_ID wid, const char *title);
void		GrSetWindowBackgroundColor(GR_WINDOW_ID wid, GR_COLOR color);
void		GrSetBorderColor(GR_WINDOW_ID wid, GR_COLOR color);
void		GrClearArea(GR_WINDOW_ID wid, GR_COORD x, GR_COORD y,
			GR_SIZE width, GR_SIZE height, GR_BOOL exposeflag);
#define GrClearWindow(wid, exposeflag) GrClearArea(wid, 0, 0, 0, 0, exposeflag)
void		GrCloseWindow(GR_WINDOW_ID wid);
void		GrKillWindow(GR_WINDOW_ID wid);
void		GrSetFocus(GR_WINDOW_ID wid);
GR_WINDOW_ID	GrGetFocus(void);
void		GrSelectEvents(GR_WINDOW_ID wid, GR_EVENT_MASK eventmask);
GR_BOOL		GrGrabKey(GR_WINDOW_ID wid, GR_KEY key, int type);
void		GrUngrabKey(GR_WINDOW_ID wid, GR_KEY key);

void		GrGetNextEvent(GR_EVENT *ep);
void		GrGetNextEventTimeout(GR_EVENT *ep, GR_TIMEOUT timeout);
void		GrCheckNextEvent(GR_EVENT *ep);
int		GrQueueLength(void);
void		GrRegisterInput(int fd);
void		GrUnregisterInput(int fd);
void		GrError(const char *fmt, ...);
GR_CURSOR_ID	GrNewCursor(GR_SIZE width, GR_SIZE height, GR_COORD hotx,
			GR_COORD hoty, GR_COLOR fg, GR_COLOR bg,
			GR_BITMAP *fgbitmap, GR_BITMAP *bgbitmap);
void		GrSetWindowCursor(GR_WINDOW_ID wid, GR_CURSOR_ID cid);
void		GrDestroyCursor(GR_CURSOR_ID cid);
void		GrPrepareSelect(int *maxfd, void *rfdset);
void		GrServiceSelect(void *rfdset, GR_FNCALLBACKEVENT fncb);

GR_GC_ID	GrNewGC(void);
GR_GC_ID	GrCopyGC(GR_GC_ID gc);
void		GrDestroyGC(GR_GC_ID gc);
void		GrGetGCInfo(GR_GC_ID gc, GR_GC_INFO *gcip);
void		GrSetGCForeground(GR_GC_ID gc, GR_COLOR foreground);
void		GrSetGCBackground(GR_GC_ID gc, GR_COLOR background);
void		GrSetGCUseBackground(GR_GC_ID gc, GR_BOOL flag);
void		GrSetGCMode(GR_GC_ID gc, int mode);
void		GrSetGCFont(GR_GC_ID gc, GR_FONT_ID font);
void		GrGetGCTextSize(GR_GC_ID gc, const void *str, int count,
			GR_TEXTFLAGS flags, GR_SIZE *retwidth,
			GR_SIZE *retheight, GR_SIZE *retbase);

GR_FONT_ID	GrCreateFontEx(const char *name, GR_COORD height,
			GR_COORD width, void *plogfont);
#define GrCreateFont(name, height, plogfont) \
			GrCreateFontEx((const char *)(name), height, height, plogfont)
void		GrDestroyFont(GR_FONT_ID fontid);
void		GrGetFontInfo(GR_FONT_ID font, GR_FONT_INFO *fip);

void		GrPoint(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y);
void		GrPoints(GR_DRAW_ID id, GR_GC_ID gc, GR_COUNT count,
			GR_POINT *pointtable);
void		GrLine(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x1, GR_COORD y1,
			GR_COORD x2, GR_COORD y2);
void		GrRect(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y,
			GR_SIZE width, GR_SIZE height);
void		GrFillRect(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y,
			GR_SIZE width, GR_SIZE height);
void		GrEllipse(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y,
			GR_SIZE rx, GR_SIZE ry);
void		GrFillEllipse(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x,
			GR_COORD y, GR_SIZE rx, GR_SIZE ry);
void		GrPoly(GR_DRAW_ID id, GR_GC_ID gc, GR_COUNT count,
			GR_POINT *pointtable);
void		GrFillPoly(GR_DRAW_ID id, GR_GC_ID gc, GR_COUNT count,
			GR_POINT *pointtable);
void		GrText(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y,
			const void *str, GR_COUNT count, GR_TEXTFLAGS flags);
void		GrBitmap(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y,
			GR_SIZE width, GR_SIZE height, GR_BITMAP *imagebits);
void		GrArea(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y,
			GR_SIZE width, GR_SIZE height, void *pixels,
			int pixtype);
void		GrCopyArea(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y,
			GR_SIZE width, GR_SIZE height, GR_DRAW_ID srcid,
			GR_COORD srcx, GR_COORD srcy, int op);

void		GrInjectPointerEvent(GR_COORD x, GR_COORD y, int button,
			int visible);
void		GrInjectKeyboardEvent(GR_WINDOW_ID wid, GR_KEY keyvalue,
			GR_KEYMOD modifiers, GR_SCANCODE scancode,
			GR_BOOL pressed);

/* sxwin only: write the screen as it is to a PPM file */
void		SxScreenShot(const char *path);
void		SxPaintSync(void);
void		SxFrame(void);
void		SxFrameWait(void);
long		SxWindowSerial(void);
void		SxMerge(int on);
void		SxServerStats(long *paint, long *reqs);
void		SxTitleFont(int large);
void		SxFullDrag(int on);
/*
 * For dialogs, icons and the tray. A dialog in a window of its own stays in
 * front of its owner and goes away and comes back with it; with modal, a
 * click on the owner activates the dialog. Call SxSetOwner() before
 * GrMapWindow(). An icon is 16 x 16 letters (src/sxdesk/gen_icons.py). The
 * tray is the desktop's window beside the clock: a program puts an icon
 * there by making a 16 x 16 child of SxTray(), at x -20; the desktop moves
 * it to its place. 0: there is no desktop. SxFullScreen(wid, 1) gives a
 * window the whole screen, without its title and over the taskbar.
 */
void		SxSetOwner(GR_WINDOW_ID wid, GR_WINDOW_ID owner, int modal);
GR_WINDOW_ID	SxGetOwner(GR_WINDOW_ID wid);
void		SxSetMinSize(GR_WINDOW_ID wid, GR_SIZE width, GR_SIZE height);
int		SxFullScreen(GR_WINDOW_ID wid, int on);
void		SxSetIcon(GR_WINDOW_ID wid, const char *art);
int		SxGetIcon(GR_WINDOW_ID wid, char *art);
GR_WINDOW_ID	SxTray(void);
void		SxSetTray(GR_WINDOW_ID wid);
GR_KEYMOD	SxKeyMods(void);
int		SxTrackMouse(GR_WINDOW_ID wid, GR_COORD *x, GR_COORD *y);

/*
 * The clipboard (clip.c). To copy: SxClipNew(), then SxClipAdd() for each
 * form the content comes in, in as many pieces as you like, then
 * SxClipDone(), which returns -1 when there was no room for it. To paste:
 * SxClipOpen() gives a file to read, or -1 when there is nothing in that
 * form. A copy replaces everything that was there, in every form.
 */
#define SX_CLIP_TEXT	0	/* text, with \n at the end of a line */
#define SX_CLIP_PICTURE	1	/* a struct sx_clip_pic, the pixels, the mask */
#define SX_CLIP_FILES	2	/* lines: "copy" or "cut", the folder, and the
				 * name of each file in it */

struct sx_clip_pic {
	char id[4];		/* "SXP1" */
	int w, h;
	int bpp;		/* bytes a pixel: 1 grey, 3 red, green, blue */
	int mask;		/* w * h more bytes follow: 128 up is picture */
};

void		SxClipNew(void);
void		SxClipAdd(int form, const void *data, long len);
int		SxClipDone(void);
int		SxClipHas(int form);
int		SxClipOpen(int form);
char		*SxClipText(long max);
int		SxClipPutText(const char *s, long len);

#ifdef __cplusplus
}
#endif

#endif
