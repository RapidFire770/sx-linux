/*
 * proto.h: what sxwin and its programs say to each other over the Unix
 * socket (/tmp/.sxwin, or $SXWIN_SOCKET).
 *
 * Every message starts with struct sx_hdr; len counts the whole message.
 * Programs send requests and the server answers some of them with an
 * SX_REPLY; events come as SX_EVENT messages holding a GR_EVENT. Both
 * sides are the same program build (the library is linked into every
 * program), so structures go over as they are in memory.
 *
 * Programs pick their own ids for windows (from the id range the server
 * gives them in SX_HELLO's reply), and keep GCs and fonts to themselves:
 * a drawing request carries the colours, mode and font it needs. So only
 * questions wait for an answer, never drawing.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef SXWIN_PROTO_H
#define SXWIN_PROTO_H

#include <stdint.h>

#define SX_SOCKET	"/tmp/.sxwin"
#define SX_IDSHIFT	20		/* program n owns ids n << 20 .. */

struct sx_hdr {
	uint16_t type;
	uint16_t pad;
	uint32_t len;
};

/* server to program */
enum { SX_EVENT = 1, SX_REPLY,
	SX_PAINTED	/* the screen shows the frame (SX_FRAME) */
};

/* program to server */
enum {
	SX_HELLO = 1,	/* pid -> reply idbase */
	SX_NEWWIN,
	SX_DESTROY,
	SX_MAP,
	SX_UNMAP,
	SX_RAISE,
	SX_LOWER,
	SX_MOVE,
	SX_RESIZE,
	SX_REPARENT,
	SX_WININFO,	/* -> reply GR_WINDOW_INFO */
	SX_SETPROPS,
	SX_GETPROPS,	/* -> reply sx_props + title */
	SX_SETBG,
	SX_SETBORDERCOLOR,
	SX_CLEAR,
	SX_CLOSEWIN,
	SX_KILLWIN,
	SX_SETFOCUS,
	SX_GETFOCUS,	/* -> reply id */
	SX_SELECT,
	SX_GRABKEY,	/* -> reply int */
	SX_UNGRABKEY,
	SX_SCREENINFO,	/* -> reply sx_screen */
	SX_GETSYSCOLOR,	/* -> reply color */
	SX_SETSYSCOLOR,
	SX_SYNC,	/* -> empty reply */
	SX_BELL,
	SX_POINTS,
	SX_LINE,
	SX_RECT,
	SX_FILLRECT,
	SX_ELLIPSE,
	SX_POLY,
	SX_TEXT,
	SX_BITMAP,
	SX_COPYAREA,
	SX_AREA,	/* a[0..3] x y w h; then w*h colour numbers */
	SX_INJECTPTR,
	SX_INJECTKEY,
	SX_SCREENSHOT,
	SX_TITLEFONT,	/* a[0] 1: title bars in SystemBold */
	SX_IDLE,	/* the program waits for events: its drawing is done;
			   id = how many events it has read */
	SX_FRAME,	/* the program goes on, but its drawing so far belongs
			   on the screen -> SX_PAINTED; id as for SX_IDLE */
	SX_SERIAL,	/* -> reply int: changes when any window does */
	SX_FULLDRAG,	/* a[0] 1: a title-bar drag moves the whole window */
	SX_NREQ
};

/* one request: header, then the fields of the struct below */
struct sx_req {
	struct sx_hdr h;
	uint32_t id;
	int32_t a[8];		/* meaning depends on the request */
};

/* how to draw: in every drawing request */
struct sx_draw {
	struct sx_hdr h;
	uint32_t id;		/* window */
	uint8_t fg, bg;		/* VGA colour numbers 0-15 */
	uint8_t usebg;
	uint8_t mode;		/* GR_MODE_COPY / XOR / OR / AND */
	uint8_t font;		/* sx_fonts[] in common.h */
	uint8_t pad[3];
	int32_t a[8];
	/* then points, text or bitmap words for some requests */
};

/* SX_NEWWIN: a[0..3] x y w h, a[4] border, a[5] bg, a[6] bordercolor,
 * a[7] parent; then struct sx_newwin_x and the title */
struct sx_newwin_x {
	uint32_t props;
	uint32_t inputonly;
	uint32_t titlelen;
};

/* SX_SETPROPS: struct sx_props then the title (titlelen bytes) */
struct sx_props {
	uint32_t flags;
	uint32_t props;
	uint32_t background;
	int32_t bordersize;
	uint32_t bordercolor;
	uint32_t titlelen;
};

struct sx_screen {
	int32_t xpos, ypos;
};

#endif
