/*
 * sxradio.h - a Windows 95 style radio button (12x12), drawn with
 * GrBitmap one colour at a time. Used by Settings and Backup.
 *
 *   sx_radio(win, gc, x, y, on);
 */
#ifndef SXRADIO_H
#define SXRADIO_H

static const char sx_radio_art[] =
	"....dddd...."
	"..ddkkkkdd.."
	".dwkwwwwkww."
	".dkwwwwwwlw."
	"dkwwwkkwwwlw"
	"dkwwkkkkwwlw"
	"dkwwkkkkwwlw"
	"dkwwwkkwwwlw"
	".dkwwwwwwlw."
	".dwlwwwwlww."
	"..wwllllww.."
	"....wwww....";

/* '.' is transparent; the middle dot is drawn only when on */
static void sx_radio(GR_WINDOW_ID w, GR_GC_ID g, int x, int y, int on)
{
	static const char keys[] = "dkwl";
	static const GR_COLOR cols[4] = {
		GR_RGB(128, 128, 128), GR_RGB(0, 0, 0),
		GR_RGB(255, 255, 255), GR_RGB(192, 192, 192) };
	GR_BITMAP bits[12];
	int c, i, px, py;

	for (c = 0; c < 4; c++) {
		memset(bits, 0, sizeof(bits));
		for (py = 0, i = 0; py < 12; py++)
			for (px = 0; px < 12; px++, i++) {
				char a = sx_radio_art[i];

				if (!on && a == 'k' && py >= 4 && py <= 7 && px >= 4 && px <= 7)
					a = 'w';
				if (a == keys[c])
					bits[py] |= 0x8000 >> px;
			}
		GrSetGCForeground(g, cols[c]);
		GrBitmap(w, g, x, y, 12, 12, bits);
	}
}

#endif
