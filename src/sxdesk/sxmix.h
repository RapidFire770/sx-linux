/*
 * sxmix.h - the 16 colours of the screen, and which of them together look
 * like another one: the PDF Reader's and Paint's.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef SXMIX_H
#define SXMIX_H

/* the screen's colours, as sx_palette in ../sxwin/common.h */
static const unsigned char pal[16][3] = {
	{   0,   0,   0 }, {   0,   0, 128 }, {   0, 128,   0 }, {   0, 128, 128 },
	{ 128,   0,   0 }, { 128,   0, 128 }, { 128, 128,   0 }, { 192, 192, 192 },
	{ 128, 128, 128 }, {   0,   0, 255 }, {   0, 255,   0 }, {   0, 255, 255 },
	{ 255,   0,   0 }, { 255,   0, 255 }, { 255, 255,   0 }, { 255, 255, 255 },
};
static const unsigned char bayer4[16] = {
	0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5
};
/* the same: 0, 128, 192, 255 */
static const unsigned char pal_step[16][3] = {
	{ 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 }, { 0, 1, 1 }, { 1, 0, 0 }, { 1, 0, 1 },
	{ 1, 1, 0 }, { 2, 2, 2 }, { 1, 1, 1 }, { 0, 0, 3 }, { 0, 3, 0 }, { 0, 3, 3 },
	{ 3, 0, 0 }, { 3, 0, 3 }, { 3, 3, 0 }, { 3, 3, 3 },
};

static int grey_step(int v, int t)
{
	static const unsigned char gv[5] = { 0, 128, 192, 255, 255 }, gc[5] = { 0, 8, 7, 15, 15 };
	int k = v < 128 ? 0 : v < 192 ? 1 : 2;

	return (v - gv[k]) * 16 / (gv[k + 1] - gv[k]) > t ? gc[k + 1] : gc[k];
}

/*
 * Sixteen of the screen's colours that look like r, g, b together: one
 * after the other the one that brings the mean nearest, but rather one
 * near the colour itself, which gives a calmer pattern. Then in the order
 * of their brightness into the 4 x 4 dither. (The nearest colour to a
 * dithered r, g, b makes most light colours grey and orange olive.)
 *
 * What is missing so far, times a colour, says how much that colour would
 * help. It is kept as one number for each colour: a round adds the same
 * to it every time (gain), and takes off what the colour chosen has in
 * common with it (same). A photo needs a thousand of these.
 */
static void mix(int r, int g, int b, unsigned char out[16])
{
	static const unsigned char order[16] = { 0, 1, 9, 4, 5, 2, 12, 3, 13, 6, 8, 10, 11, 7, 14, 15 };
	static const unsigned char weight[3] = { 3, 4, 3 };
	static int same[16][16], ready;
	int score[16], gain[16], want[3] = { r, g, b }, i, k, c, n[16] = { 0 };
	const int *off;
	unsigned char line[16];

	if (!ready) {
		for (i = 0; i < 16; i++)
			for (c = 0; c < 16; c++)
				for (k = 0; k < 3; k++)
					same[i][c] += pal[i][k] * pal[c][k] * weight[k] * 2;
		ready = 1;
	}
	for (c = 0; c < 16; c++) {
		score[c] = gain[c] = 0;
		for (k = 0; k < 3; k++) {
			int p = pal[c][k], d = want[k] - p;
			score[c] += (p * p + d * d / 2) * weight[k];
			gain[c] += want[k] * p * weight[k] * 2;
		}
	}
	off = same[0];				/* black: nothing yet */
	for (i = 0; i < 16; i++) {
		int best = 0, bd = 0x7fffffff;
		for (c = 0; c < 16; c++) {
			int d = score[c] + off[c] - gain[c];
			score[c] = d;
			if (d < bd) {
				bd = d;
				best = c;
			}
		}
		n[best]++;
		off = same[best];
	}
	for (i = k = 0; i < 16; i++)
		for (c = order[i]; n[c] > 0; n[c]--)
			line[k++] = c;
	for (i = 0; i < 16; i++)
		out[i] = line[bayer4[i]];
}

#endif
