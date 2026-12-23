/*----------------------------------------------------------------------------/
/ TJpgDec - Tiny JPEG Decompressor R0.03                      (C)ChaN, 2021
/-----------------------------------------------------------------------------/
/ The TJpgDec is a generic JPEG decompressor module for tiny embedded systems.
/ This is a free software that opened for education, research and commercial
/  developments under license policy of following terms.
/
/  Copyright (C) 2021, ChaN, all right reserved.
/
/ * The TJpgDec module is a free software and there is NO WARRANTY.
/ * No restriction on use. You can use, modify and redistribute it for
/   personal, non-profit or commercial products UNDER YOUR RESPONSIBILITY.
/ * Redistributions of source code must retain the above copyright notice.
/
/-----------------------------------------------------------------------------/
/ Oct 04, 2011 R0.01  First release.
/ Feb 19, 2012 R0.01a Fixed decompression fails when scan starts with an escape seq.
/ Sep 03, 2012 R0.01b Added JD_TBLCLIP option.
/ Mar 16, 2019 R0.01c Supprted stdint.h.
/ Jul 01, 2020 R0.01d Fixed wrong integer type usage.
/ May 08, 2021 R0.02  Supprted grayscale image. Separated configuration options.
/ Jun 11, 2021 R0.02a Some performance improvement.
/ Jul 01, 2021 R0.03  Added JD_FASTDECODE option.
/                     Some performance improvement.
/ SX-Linux (sxview, sxread): the reading of a block, the reduced sizes and
/  the output are ours, see "from the bits to a block" below; what is left
/  of the original are the headers and tables, the restart markers and the
/  8 x 8 IDCT.
/----------------------------------------------------------------------------*/

#include "tjpgd.h"


#if JD_FASTDECODE != 2 || JD_FORMAT != 0 || !JD_USE_SCALE || !JD_TBLCLIP
#error SX-Linux: only these settings are left
#else
#define HUFF_BIT	10	/* Bit length to apply fast huffman decode */
#define HUFF_LEN	(1 << HUFF_BIT)
#define HUFF_MASK	(HUFF_LEN - 1)
#endif


/*-----------------------------------------------*/
/* Zigzag-order to raster-order conversion table */
/*-----------------------------------------------*/

static const uint8_t Zig[64] = {	/* Zigzag-order to raster-order conversion table */
	 0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
	12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
	35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
	58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};



/*-------------------------------------------------*/
/* Input scale factor of Arai algorithm            */
/* (scaled up 16 bits for fixed point operations)  */
/*-------------------------------------------------*/

static const uint16_t Ipsf[64] = {	/* See also aa_idct.png */
	(uint16_t)(1.00000*8192), (uint16_t)(1.38704*8192), (uint16_t)(1.30656*8192), (uint16_t)(1.17588*8192), (uint16_t)(1.00000*8192), (uint16_t)(0.78570*8192), (uint16_t)(0.54120*8192), (uint16_t)(0.27590*8192),
	(uint16_t)(1.38704*8192), (uint16_t)(1.92388*8192), (uint16_t)(1.81226*8192), (uint16_t)(1.63099*8192), (uint16_t)(1.38704*8192), (uint16_t)(1.08979*8192), (uint16_t)(0.75066*8192), (uint16_t)(0.38268*8192),
	(uint16_t)(1.30656*8192), (uint16_t)(1.81226*8192), (uint16_t)(1.70711*8192), (uint16_t)(1.53636*8192), (uint16_t)(1.30656*8192), (uint16_t)(1.02656*8192), (uint16_t)(0.70711*8192), (uint16_t)(0.36048*8192),
	(uint16_t)(1.17588*8192), (uint16_t)(1.63099*8192), (uint16_t)(1.53636*8192), (uint16_t)(1.38268*8192), (uint16_t)(1.17588*8192), (uint16_t)(0.92388*8192), (uint16_t)(0.63638*8192), (uint16_t)(0.32442*8192),
	(uint16_t)(1.00000*8192), (uint16_t)(1.38704*8192), (uint16_t)(1.30656*8192), (uint16_t)(1.17588*8192), (uint16_t)(1.00000*8192), (uint16_t)(0.78570*8192), (uint16_t)(0.54120*8192), (uint16_t)(0.27590*8192),
	(uint16_t)(0.78570*8192), (uint16_t)(1.08979*8192), (uint16_t)(1.02656*8192), (uint16_t)(0.92388*8192), (uint16_t)(0.78570*8192), (uint16_t)(0.61732*8192), (uint16_t)(0.42522*8192), (uint16_t)(0.21677*8192),
	(uint16_t)(0.54120*8192), (uint16_t)(0.75066*8192), (uint16_t)(0.70711*8192), (uint16_t)(0.63638*8192), (uint16_t)(0.54120*8192), (uint16_t)(0.42522*8192), (uint16_t)(0.29290*8192), (uint16_t)(0.14932*8192),
	(uint16_t)(0.27590*8192), (uint16_t)(0.38268*8192), (uint16_t)(0.36048*8192), (uint16_t)(0.32442*8192), (uint16_t)(0.27590*8192), (uint16_t)(0.21678*8192), (uint16_t)(0.14932*8192), (uint16_t)(0.07612*8192)
};



/*---------------------------------------------*/
/* Conversion table for fast clipping process  */
/*---------------------------------------------*/

#if JD_TBLCLIP

#define BYTECLIP(v) Clip8[(unsigned int)(v) & 0x3FF]

static const uint8_t Clip8[1024] = {
	/* 0..255 */
	0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
	32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63,
	64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95,
	96, 97, 98, 99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126, 127,
	128, 129, 130, 131, 132, 133, 134, 135, 136, 137, 138, 139, 140, 141, 142, 143, 144, 145, 146, 147, 148, 149, 150, 151, 152, 153, 154, 155, 156, 157, 158, 159,
	160, 161, 162, 163, 164, 165, 166, 167, 168, 169, 170, 171, 172, 173, 174, 175, 176, 177, 178, 179, 180, 181, 182, 183, 184, 185, 186, 187, 188, 189, 190, 191,
	192, 193, 194, 195, 196, 197, 198, 199, 200, 201, 202, 203, 204, 205, 206, 207, 208, 209, 210, 211, 212, 213, 214, 215, 216, 217, 218, 219, 220, 221, 222, 223,
	224, 225, 226, 227, 228, 229, 230, 231, 232, 233, 234, 235, 236, 237, 238, 239, 240, 241, 242, 243, 244, 245, 246, 247, 248, 249, 250, 251, 252, 253, 254, 255,
	/* 256..511 */
	255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
	255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
	255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
	255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
	255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
	255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
	255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
	255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
	/* -512..-257 */
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	/* -256..-1 */
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

#else	/* JD_TBLCLIP */

static uint8_t BYTECLIP (int val)
{
	if (val < 0) return 0;
	else if (val > 255) return 255;
	return (uint8_t)val;
}

#endif



/*-----------------------------------------------------------------------*/
/* Allocate a memory block from memory pool                              */
/*-----------------------------------------------------------------------*/

static void* alloc_pool (	/* Pointer to allocated memory block (NULL:no memory available) */
	JDEC* jd,				/* Pointer to the decompressor object */
	size_t ndata			/* Number of bytes to allocate */
)
{
	char *rp = 0;


	ndata = (ndata + 3) & ~3;			/* Align block size to the word boundary */

	if (jd->sz_pool >= ndata) {
		jd->sz_pool -= ndata;
		rp = (char*)jd->pool;			/* Get start of available memory pool */
		jd->pool = (void*)(rp + ndata);	/* Allocate requierd bytes */
	}

	return (void*)rp;	/* Return allocated memory block (NULL:no memory to allocate) */
}




/*-----------------------------------------------------------------------*/
/* Create de-quantization and prescaling tables with a DQT segment       */
/*-----------------------------------------------------------------------*/

static JRESULT create_qt_tbl (	/* 0:OK, !0:Failed */
	JDEC* jd,				/* Pointer to the decompressor object */
	const uint8_t* data,	/* Pointer to the quantizer tables */
	size_t ndata			/* Size of input data */
)
{
	unsigned int i, zi;
	uint8_t d;
	int32_t *pb;


	while (ndata) {	/* Process all tables in the segment */
		if (ndata < 65) return JDR_FMT1;	/* Err: table size is unaligned */
		ndata -= 65;
		d = *data++;							/* Get table property */
		if (d & 0xF0) return JDR_FMT1;			/* Err: not 8-bit resolution */
		i = d & 3;								/* Get table ID */
		pb = alloc_pool(jd, 64 * sizeof (int32_t));/* Allocate a memory block for the table */
		if (!pb) return JDR_MEM1;				/* Err: not enough memory */
		jd->qttbl[i] = pb;						/* Register the table */
		for (i = 0; i < 64; i++) {				/* Load the table */
			zi = Zig[i];						/* Zigzag-order to raster-order conversion */
			pb[zi] = (int32_t)((uint32_t)*data++ * Ipsf[zi]);	/* Apply scale factor of Arai algorithm to the de-quantizers */
		}
	}

	return JDR_OK;
}




/*-----------------------------------------------------------------------*/
/* Create huffman code tables with a DHT segment                         */
/*-----------------------------------------------------------------------*/

static JRESULT create_huffman_tbl (	/* 0:OK, !0:Failed */
	JDEC* jd,					/* Pointer to the decompressor object */
	const uint8_t* data,		/* Pointer to the packed huffman tables */
	size_t ndata				/* Size of input data */
)
{
	unsigned int i, j, b, cls, num;
	size_t np;
	uint8_t d, *pb, *pd;
	uint16_t hc, *ph;


	while (ndata) {	/* Process all tables in the segment */
		if (ndata < 17) return JDR_FMT1;	/* Err: wrong data size */
		ndata -= 17;
		d = *data++;						/* Get table number and class */
		if (d & 0xEE) return JDR_FMT1;		/* Err: invalid class/number */
		cls = d >> 4; num = d & 0x0F;		/* class = dc(0)/ac(1), table number = 0/1 */
		pb = alloc_pool(jd, 16);			/* Allocate a memory block for the bit distribution table */
		if (!pb) return JDR_MEM1;			/* Err: not enough memory */
		jd->huffbits[num][cls] = pb;
		for (np = i = 0; i < 16; i++) {		/* Load number of patterns for 1 to 16-bit code */
			np += (pb[i] = *data++);		/* Get sum of code words for each code */
		}
		ph = alloc_pool(jd, np * sizeof (uint16_t));/* Allocate a memory block for the code word table */
		if (!ph) return JDR_MEM1;			/* Err: not enough memory */
		jd->huffcode[num][cls] = ph;
		hc = 0;
		for (j = i = 0; i < 16; i++) {		/* Re-build huffman code word table */
			b = pb[i];
			while (b--) ph[j++] = hc++;
			hc <<= 1;
		}

		if (ndata < np) return JDR_FMT1;	/* Err: wrong data size */
		ndata -= np;
		pd = alloc_pool(jd, np);			/* Allocate a memory block for the decoded data */
		if (!pd) return JDR_MEM1;			/* Err: not enough memory */
		jd->huffdata[num][cls] = pd;
		for (i = 0; i < np; i++) {			/* Load decoded data corresponds to each code word */
			d = *data++;
			if (!cls && d > 11) return JDR_FMT1;
			pd[i] = d;
		}
		{	/* SX-Linux: one kind of table for DC and AC codes: b15..b8
			 * the length of the code and its data bits together, b7..b0
			 * zero run and data length; 0xFFFF: maybe a longer code */
			unsigned int span, td, ti;
			uint16_t *tbl;

			tbl = alloc_pool(jd, HUFF_LEN * sizeof (uint16_t));
			if (!tbl) return JDR_MEM1;		/* Err: not enough memory */
			jd->hufflut[num][cls] = tbl;
			memset(tbl, 0xFF, HUFF_LEN * sizeof (uint16_t));
			for (i = b = 0; b < HUFF_BIT; b++) {	/* Create LUT */
				for (j = pb[b]; j; j--) {
					ti = ph[i] << (HUFF_BIT - 1 - b) & HUFF_MASK;	/* Index of input pattern for the code */
					td = pd[i++];
					td |= (b + 1 + (td & 15)) << 8;
					for (span = 1 << (HUFF_BIT - 1 - b); span; span--, tbl[ti++] = (uint16_t)td) ;
				}
			}
			jd->longofs[num][cls] = i;	/* Code table offset for long code */
		}
	}

	return JDR_OK;
}




/*-----------------------------------------------------------------------*/
/* Process restart interval                                              */
/*-----------------------------------------------------------------------*/

static JRESULT restart (
	JDEC* jd,		/* Pointer to the decompressor object */
	uint16_t rstn	/* Expected restert sequense number */
)
{
	unsigned int i;
	uint8_t *dp = jd->dptr;
	size_t dc = jd->dctr;

#if JD_FASTDECODE == 0
	uint16_t d = 0;

	/* Get two bytes from the input stream */
	for (i = 0; i < 2; i++) {
		if (!dc) {	/* No input data is available, re-fill input buffer */
			dp = jd->inbuf;
			dc = jd->infunc(jd, dp, JD_SZBUF);
			if (!dc) return JDR_INP;
		} else {
			dp++;
		}
		dc--;
		d = d << 8 | *dp;	/* Get a byte */
	}
	jd->dptr = dp; jd->dctr = dc; jd->dbit = 0;

	/* Check the marker */
	if ((d & 0xFFD8) != 0xFFD0 || (d & 7) != (rstn & 7)) {
		return JDR_FMT1;	/* Err: expected RSTn marker is not detected (may be collapted data) */
	}

#else
	uint16_t marker;


	if (jd->marker) {	/* Generate a maker if it has been detected */
		marker = 0xFF00 | jd->marker;
		jd->marker = 0;
	} else {
		marker = 0;
		for (i = 0; i < 2; i++) {	/* Get a restart marker */
			if (!dc) {		/* No input data is available, re-fill input buffer */
				dp = jd->inbuf;
				dc = jd->infunc(jd, dp, JD_SZBUF);
				if (!dc) return JDR_INP;
			}
			marker = (marker << 8) | *dp++;	/* Get a byte */
			dc--;
		}
		jd->dptr = dp; jd->dctr = dc;
	}

	/* Check the marker */
	if ((marker & 0xFFD8) != 0xFFD0 || (marker & 7) != (rstn & 7)) {
		return JDR_FMT1;	/* Err: expected RSTn marker was not detected (may be collapted data) */
	}

	jd->dbit = 0;			/* Discard stuff bits */
#endif

	jd->dcv[2] = jd->dcv[1] = jd->dcv[0] = 0;	/* Reset DC offset */
	return JDR_OK;
}




/*-----------------------------------------------------------------------*/
/* Apply Inverse-DCT in Arai Algorithm (see also aa_idct.png)            */
/*-----------------------------------------------------------------------*/

static void block_idct (
	int32_t* src,	/* Input block data (de-quantized and pre-scaled for Arai Algorithm) */
	jd_yuv_t* dst	/* Pointer to the destination to store the block as byte array */
)
{
	const int32_t M13 = (int32_t)(1.41421*4096), M2 = (int32_t)(1.08239*4096), M4 = (int32_t)(2.61313*4096), M5 = (int32_t)(1.84776*4096);
	int32_t v0, v1, v2, v3, v4, v5, v6, v7;
	int32_t t10, t11, t12, t13;
	int i;

	/* Process columns */
	for (i = 0; i < 8; i++) {
		if (!(src[8 * 1] | src[8 * 2] | src[8 * 3] | src[8 * 4] | src[8 * 5] | src[8 * 6] | src[8 * 7])) {
			/* SX-Linux: most columns of a scan have nothing here */
			v0 = src[0];
			if (v0) src[8 * 1] = src[8 * 2] = src[8 * 3] = src[8 * 4] = src[8 * 5] = src[8 * 6] = src[8 * 7] = v0;
			src++;
			continue;
		}
		v0 = src[8 * 0];	/* Get even elements */
		v1 = src[8 * 2];
		v2 = src[8 * 4];
		v3 = src[8 * 6];

		t10 = v0 + v2;		/* Process the even elements */
		t12 = v0 - v2;
		t11 = (v1 - v3) * M13 >> 12;
		v3 += v1;
		t11 -= v3;
		v0 = t10 + v3;
		v3 = t10 - v3;
		v1 = t11 + t12;
		v2 = t12 - t11;

		v4 = src[8 * 7];	/* Get odd elements */
		v5 = src[8 * 1];
		v6 = src[8 * 5];
		v7 = src[8 * 3];

		t10 = v5 - v4;		/* Process the odd elements */
		t11 = v5 + v4;
		t12 = v6 - v7;
		v7 += v6;
		v5 = (t11 - v7) * M13 >> 12;
		v7 += t11;
		t13 = (t10 + t12) * M5 >> 12;
		v4 = t13 - (t10 * M2 >> 12);
		v6 = t13 - (t12 * M4 >> 12) - v7;
		v5 -= v6;
		v4 -= v5;

		src[8 * 0] = v0 + v7;	/* Write-back transformed values */
		src[8 * 7] = v0 - v7;
		src[8 * 1] = v1 + v6;
		src[8 * 6] = v1 - v6;
		src[8 * 2] = v2 + v5;
		src[8 * 5] = v2 - v5;
		src[8 * 3] = v3 + v4;
		src[8 * 4] = v3 - v4;

		src++;	/* Next column */
	}

	/* Process rows */
	src -= 8;
	for (i = 0; i < 8; i++) {
		v0 = src[0] + (128L << 8);	/* Get even elements (remove DC offset (-128) here) */
		v1 = src[2];
		v2 = src[4];
		v3 = src[6];

		t10 = v0 + v2;				/* Process the even elements */
		t12 = v0 - v2;
		t11 = (v1 - v3) * M13 >> 12;
		v3 += v1;
		t11 -= v3;
		v0 = t10 + v3;
		v3 = t10 - v3;
		v1 = t11 + t12;
		v2 = t12 - t11;

		v4 = src[7];				/* Get odd elements */
		v5 = src[1];
		v6 = src[5];
		v7 = src[3];

		t10 = v5 - v4;				/* Process the odd elements */
		t11 = v5 + v4;
		t12 = v6 - v7;
		v7 += v6;
		v5 = (t11 - v7) * M13 >> 12;
		v7 += t11;
		t13 = (t10 + t12) * M5 >> 12;
		v4 = t13 - (t10 * M2 >> 12);
		v6 = t13 - (t12 * M4 >> 12) - v7;
		v5 -= v6;
		v4 -= v5;

		/* Descale the transformed values 8 bits and output a row */
#if JD_FASTDECODE >= 1
		dst[0] = (int16_t)((v0 + v7) >> 8);
		dst[7] = (int16_t)((v0 - v7) >> 8);
		dst[1] = (int16_t)((v1 + v6) >> 8);
		dst[6] = (int16_t)((v1 - v6) >> 8);
		dst[2] = (int16_t)((v2 + v5) >> 8);
		dst[5] = (int16_t)((v2 - v5) >> 8);
		dst[3] = (int16_t)((v3 + v4) >> 8);
		dst[4] = (int16_t)((v3 - v4) >> 8);
#else
		dst[0] = BYTECLIP((v0 + v7) >> 8);
		dst[7] = BYTECLIP((v0 - v7) >> 8);
		dst[1] = BYTECLIP((v1 + v6) >> 8);
		dst[6] = BYTECLIP((v1 - v6) >> 8);
		dst[2] = BYTECLIP((v2 + v5) >> 8);
		dst[5] = BYTECLIP((v2 - v5) >> 8);
		dst[3] = BYTECLIP((v3 + v4) >> 8);
		dst[4] = BYTECLIP((v3 - v4) >> 8);
#endif

		dst += 8; src += 8;	/* Next row */
	}
}




/*-----------------------------------------------------------------------*/
/* SX-Linux: from the bits to a block of 8, 4, 2 or 1 pixels across       */
/*-----------------------------------------------------------------------*/
/* Upstream reads one code, then its data bits, through a function each,
 * keeps all 64 values of a block and hands every few pixels to the
 * program as RGB. A page scanned at 300 dpi has 130,000 blocks, so on a
 * 386SX that was most of a minute. Here:
 *
 * - load_block() keeps the bits in registers and takes two bytes at once.
 * - The mean of each 2x2 (or 4x4) square of a block is itself a small
 *   cosine sum of its values: for 2x2 squares a 4-point IDCT of the values
 *   folded in two (u and 8-u; 4 drops out), for 4x4 squares only the first
 *   and the odd ones count, each with one factor and a sign. So at 1/2 a
 *   value is added to one of 16 places and at 1/4 to one of 4, and the
 *   sums are nearly the pixels. Each component has a table with the
 *   place and the factor (quantizer included) of its 64 values.
 * - The pixels go straight into the picture (px, pw x ph, bpp bytes each),
 *   and the program hears once for each row of blocks. */

#define NOWHERE	255	/* this value isn't needed */

struct jcomp {
	int32_t q[64];		/* factors, in zigzag order */
	uint8_t place[80];	/* where each value goes; past 63 for damaged files */
	uint8_t id;		/* Huffman table */
	uint8_t bs;		/* this component's own reduction, 0 to 3 */
};

/* the places and factors for a component at 1/(1 << bs) */
static void comp_tables (struct jcomp* c, const int32_t* dqf, unsigned int bs)
{
	/* cos(u pi / 16) terms over the Arai scale factors, times 1024 */
	static const int16_t quarter[8] = { 1024, 669, 0, -277, 0, 277, 0, -669 };
	static const int16_t half[8] = { 1024, 946, 724, 946, 0, -946, -724, -946 };
	static const uint8_t fold[8] = { 0, 1, 2, 3, 0, 3, 2, 1 };
	unsigned int z, u, v, i;

	c->bs = bs;
	memset(c->place, NOWHERE, sizeof (c->place));
	for (z = 0; z < 64; z++) {
		i = Zig[z]; u = i & 7; v = i >> 3;
		c->q[z] = dqf[i];
		if (bs == 0) {
			c->place[z] = i;
		} else if (bs == 1 && u != 4 && v != 4) {
			c->place[z] = fold[v] * 4 + fold[u];
			c->q[z] = (int32_t)((int64_t)dqf[i] * half[u] * half[v] >> 20);
		} else if (bs == 2 && (!u || (u & 1)) && (!v || (v & 1))) {
			c->place[z] = (v & 1) * 2 + (u & 1);
			c->q[z] = (int32_t)((int64_t)dqf[i] * quarter[u] * quarter[v] >> 20);
		}
	}
}

/* 1/2: 4 x 4 sums into 4 x 4 pixels. The places carry the factor of the
 * even part and the larger one of the odd part; 424 is the ratio of the
 * odd part's two factors (tan 22.5 degrees) times 1024 */
static void block_idct4 (int32_t* s, jd_yuv_t* dst)
{
	int32_t e0, e1, o0, o1, g1, g3;
	int i;

	for (i = 0; i < 4; i++, s++) {	/* columns */
		if (!(s[4] | s[8] | s[12])) {
			s[4] = s[8] = s[12] = s[0];
			continue;
		}
		e0 = s[0] + s[8]; e1 = s[0] - s[8];
		g1 = s[4]; g3 = s[12];
		o0 = g1 + (g3 * 424 >> 10); o1 = (g1 * 424 >> 10) - g3;
		s[0] = e0 + o0; s[4] = e1 + o1; s[8] = e1 - o1; s[12] = e0 - o0;
	}
	s -= 4;
	for (i = 0; i < 4; i++, s += 4, dst += 4) {	/* rows */
		e1 = s[0] + (128L << 8) + 128;
		e0 = e1 + s[2]; e1 -= s[2];
		g1 = s[1]; g3 = s[3];
		o0 = g1 + (g3 * 424 >> 10); o1 = (g1 * 424 >> 10) - g3;
		dst[0] = (jd_yuv_t)((e0 + o0) >> 8);
		dst[1] = (jd_yuv_t)((e1 + o1) >> 8);
		dst[2] = (jd_yuv_t)((e1 - o1) >> 8);
		dst[3] = (jd_yuv_t)((e0 - o0) >> 8);
	}
}

/* at least n bits (25 at most) into the working register, byte by byte:
 * 0xFF 0 is a data byte, 0xFF and anything else a marker, after which
 * there are only 1 bits */
static JRESULT more_bits (JDEC* jd, unsigned int n)
{
	unsigned int d;

	while (jd->dbit < n) {
		d = 0xFF;
		if (!jd->marker) {
			if (!jd->dctr) {	/* Buffer empty, re-fill input buffer */
				jd->dptr = jd->inbuf;
				jd->dctr = jd->infunc(jd, jd->dptr, JD_SZBUF);
				if (!jd->dctr) return JDR_INP;	/* Err: read error or wrong stream termination */
			}
			d = *jd->dptr++; jd->dctr--;
			if (d == 0xFF) {
				if (!jd->dctr) {
					jd->dptr = jd->inbuf;
					jd->dctr = jd->infunc(jd, jd->dptr, JD_SZBUF);
					if (!jd->dctr) return JDR_INP;
				}
				jd->marker = *jd->dptr++; jd->dctr--;
			}
		}
		jd->wreg = jd->wreg << 8 | d;
		jd->dbit += 8;
	}
	return JDR_OK;
}

/* a code longer than HUFF_BIT, from the next 16 bits: its length << 8 and
 * its data, or 0 */
static unsigned int long_code (const JDEC* jd, unsigned int id, unsigned int cls, unsigned int bits)
{
	const uint8_t *hb = jd->huffbits[id][cls] + HUFF_BIT;				/* Bit distribution table */
	const uint16_t *hc = jd->huffcode[id][cls] + jd->longofs[id][cls];	/* Code word table */
	const uint8_t *hd = jd->huffdata[id][cls] + jd->longofs[id][cls];	/* Data table */
	unsigned int bl, nc;

	for (bl = HUFF_BIT + 1; bl <= 16; bl++) {
		for (nc = *hb++; nc; nc--, hd++) {
			if (bits >> (16 - bl) == *hc++) return bl << 8 | *hd;
		}
	}
	return 0;
}

/* The next code into c, with its data bits at the bottom of w >> nb. The
 * first test is for all but one code in a hundred the only one. */
#define SAVE_BITS { \
	jd->wreg = w; jd->dbit = nb; \
	jd->dctr -= p - jd->dptr; jd->dptr = p; \
}
#define LOAD_BITS { \
	w = jd->wreg; nb = jd->dbit; p = jd->dptr; \
	end = jd->marker ? p : p + jd->dctr;	/* none past a marker */ \
}
#define NEED(n) { \
	SAVE_BITS \
	rc = more_bits(jd, n); \
	if (rc != JDR_OK) return rc; \
	LOAD_BITS \
}
#define NEXT_CODE(lut, cls) { \
	if (nb < 16) { \
		if (end - p >= 2 && p[0] != 0xFF && p[1] != 0xFF) { \
			w = w << 16 | (uint32_t)p[0] << 8 | p[1]; \
			p += 2; nb += 16; \
		} else NEED(16) \
	} \
	c = (lut)[w >> (nb - HUFF_BIT) & HUFF_MASK]; \
	if (nb < c >> 8) { \
		if (c == 0xFFFF) { \
			c = long_code(jd, comp->id, cls, w >> (nb - 16) & 0xFFFF); \
			if (!c) return JDR_FMT1;	/* Err: code not found */ \
			nb -= c >> 8; \
			c = (c & 0xFF) | (c & 15) << 8; \
		} \
		if (nb < c >> 8) NEED(c >> 8) \
	} \
	nb -= c >> 8; \
}

/* a data length and its bits -> the value */
#define VALUE(e, s) { \
	unsigned int m = (1u << (s)) - 1; \
	e = w >> nb & m; \
	if ((unsigned int)e <= m >> 1) e -= m;	/* a negative one */ \
}

/* one block of component cmp, 8 x 8 pixels or as few as it needs */
static JRESULT load_block (JDEC* jd, unsigned int cmp, jd_yuv_t* bp)
{
	const struct jcomp *comp = jd->comp + cmp;
	const uint16_t *ac = jd->hufflut[comp->id][1];
	int32_t *tmp = (int32_t*)jd->workbuf;	/* all 0 between two blocks */
	unsigned int nb, c, z, i;
	uint8_t *p, *end;
	uint32_t w;
	JRESULT rc;
	int e;

	LOAD_BITS
	NEXT_CODE(jd->hufflut[comp->id][0], 0)
	if (c & 15) {	/* the first value: a difference */
		VALUE(e, c & 15)
		jd->dcv[cmp] += e;
	}
	for (z = 1; z < 64; ) {
		NEXT_CODE(ac, 1)
		if (c & 15) {
			z += c >> 4 & 15;	/* skip a run of zeros */
			i = comp->place[z];
			if (i != NOWHERE) {
				VALUE(e, c & 15)
				tmp[i] += (int32_t)((uint32_t)e * (uint32_t)comp->q[z]) >> 8;
			}
			z++;
		} else {
			if (!(c & 0xF0)) break;	/* no more in this block */
			z += (c >> 4 & 15) + 1;
		}
	}
	SAVE_BITS
	if (z > 64) return JDR_FMT1;	/* Too long zero run */

	e = (int32_t)((uint32_t)jd->dcv[cmp] * (uint32_t)comp->q[0]) >> 8;
	switch (comp->bs) {
	case 0:
		if (z == 1) {	/* all one colour */
			uint32_t *o = (uint32_t*)bp;
			c = (e + (128L << 8)) >> 8 & 0xFFFF;
			c |= c << 16;
			for (i = 0; i < 64 * sizeof (jd_yuv_t) / 4; i++) o[i] = c;
		} else {
			tmp[0] = e;
			block_idct(tmp, bp);
			memset(tmp, 0, 64 * sizeof (int32_t));
		}
		break;
	case 1:
		if (z == 1) {
			e = (e + (128L << 8) + 128) >> 8;
			for (i = 0; i < 16; i++) bp[i] = e;
		} else {
			tmp[0] += e;
			block_idct4(tmp, bp);
			memset(tmp, 0, 16 * sizeof (int32_t));
		}
		break;
	case 2: {
		int32_t a = e + tmp[0] + (128L << 8) + 128, b = a - tmp[1];
		int32_t s = tmp[2] + tmp[3], t = tmp[2] - tmp[3];
		a += tmp[1];
		bp[0] = (a + s) >> 8; bp[1] = (b + t) >> 8;
		bp[2] = (a - s) >> 8; bp[3] = (b - t) >> 8;
		tmp[0] = tmp[1] = tmp[2] = tmp[3] = 0;
		break;
	}
	default:
		bp[0] = (e + (128L << 8) + 128) >> 8;
	}
	return JDR_OK;
}

/* the n x n pixels of a block of grey into the picture at x, y */
static void put_grey (JDEC* jd, const jd_yuv_t* s, unsigned int x, unsigned int y, unsigned int n)
{
	uint8_t *o = jd->px + ((size_t)y * jd->pw + x) * jd->bpp;
	unsigned int i, w, h, bpp = jd->bpp;

	if (x >= jd->pw || y >= jd->ph) return;
	w = jd->pw - x < n ? jd->pw - x : n;
	h = jd->ph - y < n ? jd->ph - y : n;
	if (bpp == 1 && n == 2 && w == 2 && h == 2) {	/* most of a scan at 1/4 */
		o[0] = BYTECLIP(s[0]); o[1] = BYTECLIP(s[1]);
		o += jd->pw;
		o[0] = BYTECLIP(s[2]); o[1] = BYTECLIP(s[3]);
		return;
	}
	for ( ; h; h--, s += n, o += (size_t)jd->pw * bpp) {
		if (bpp == 1) {
			for (i = 0; i < w; i++) o[i] = BYTECLIP(s[i]);
		} else {
			for (i = 0; i < w; i++) o[3 * i] = o[3 * i + 1] = o[3 * i + 2] = BYTECLIP(s[i]);
		}
	}
}

/* A pixel's red, green and blue are summed in one number, 10 bits each and
 * 256 too much so that none goes below 0: what Y, Cr and Cb add to it, by
 * their low 10 bits, and clip256 for the sums. The 386 has too few
 * registers for three sums side by side */
static uint32_t rgb_y[1024], rgb_cr[1024], rgb_cb[1024];
static uint8_t clip256[1024];

static void colour_tables (void)
{
	int i, c;

	if (rgb_y[0]) return;
	for (i = 0; i < 1024; i++) {
		c = BYTECLIP(i) + 256;
		rgb_y[i] = (uint32_t)c << 20 | (uint32_t)c << 10 | c;
		c -= 256 + 128;
		rgb_cr[i] = ((uint32_t)((int)(1.402 * 1024) * c / 1024) << 20) -
			((uint32_t)((int)(0.714 * 1024) * c / 1024) << 10);
		rgb_cb[i] = (uint32_t)((int)(1.772 * 1024) * c / 1024) -
			((uint32_t)((int)(0.344 * 1024) * c / 1024) << 10);
		clip256[i] = BYTECLIP(i - 256);
	}
}

/* n x n pixels of Y in colour into the picture at x, y; from cb on, cr 64
 * further, are cn colour values a row. They stand for one pixel each, or
 * with half for two across, and every cv / 2 rows down there is another */
static void put_colour (JDEC* jd, const jd_yuv_t* s, unsigned int x, unsigned int y, unsigned int n,
			const jd_yuv_t* cb, unsigned int cn, unsigned int half, unsigned int cv)
{
	unsigned int w = n, h = n, iy;
	const jd_yuv_t *c, *ys, *end;
	uint32_t v, k;
	uint8_t *o;

	if (x >= jd->pw || y >= jd->ph) return;
	if (w > jd->pw - x) w = jd->pw - x;
	if (h > jd->ph - y) h = jd->ph - y;
#define PIXEL(i) { \
	v = rgb_y[ys[i] & 0x3FF] + k; \
	o[3 * i + 2] = clip256[v & 0x3FF]; \
	v >>= 10; \
	o[3 * i + 1] = clip256[v & 0x3FF]; \
	o[3 * i] = clip256[v >> 10]; \
}
	for (iy = 0; iy < h; iy++, s += n) {
		o = jd->px + ((size_t)(y + iy) * jd->pw + x) * 3;
		c = cb + (iy * cv >> 1) * cn;
		ys = s; end = s + w;
		if (half) {
			for ( ; ys < end; ys += 2, o += 6, c++) {
				k = rgb_cb[c[0] & 0x3FF] + rgb_cr[c[64] & 0x3FF];
				PIXEL(0)
				if (ys + 1 == end) break;
				PIXEL(1)
			}
		} else {
			for ( ; ys < end; ys++, o += 3, c++) {
				k = rgb_cb[c[0] & 0x3FF] + rgb_cr[c[64] & 0x3FF];
				PIXEL(0)
			}
		}
	}
}

/* the MCU at x, y of the reduced picture */
static JRESULT do_mcu (JDEC* jd, unsigned int x, unsigned int y)
{
	unsigned int nby = jd->msx * jd->msy, blk, n = 8 >> jd->scale, cn, ch, cv, bx, by;
	jd_yuv_t *bp = jd->mcubuf;
	JRESULT rc;

	if (jd->ncomp == 1 || jd->bpp == 1) {
		for (blk = 0; blk < nby; blk++) {
			rc = load_block(jd, 0, bp);
			if (rc != JDR_OK) return rc;
			put_grey(jd, bp, x + blk % jd->msx * n, y + blk / jd->msx * n, n);
		}
		for (blk = 1; blk < jd->ncomp; blk++) {	/* only read over them */
			rc = load_block(jd, blk, bp);
			if (rc != JDR_OK) return rc;
		}
		return JDR_OK;
	}
	for (blk = 0; blk < nby + 2; blk++, bp += 64) {
		rc = load_block(jd, blk < nby ? 0 : blk - nby + 1, bp);
		if (rc != JDR_OK) return rc;
	}
	cn = 8 >> jd->comp[1].bs;		/* colour values across and down */
	ch = 2 * cn / (jd->msx * n);		/* and for two pixels: 1, 2 or 4 */
	cv = 2 * cn / (jd->msy * n);
	for (by = 0, blk = 0; by < jd->msy; by++) {
		for (bx = 0; bx < jd->msx; bx++, blk++) {
			put_colour(jd, jd->mcubuf + 64 * blk, x + bx * n, y + by * n, n,
				   jd->mcubuf + 64 * nby + (by * n * cv >> 1) * cn + (bx * n * ch >> 1),
				   cn, ch == 1, cv);
		}
	}
	return JDR_OK;
}




/*-----------------------------------------------------------------------*/
/* Analyze the JPEG image and Initialize decompressor object             */
/*-----------------------------------------------------------------------*/

#define	LDB_WORD(ptr)		(uint16_t)(((uint16_t)*((uint8_t*)(ptr))<<8)|(uint16_t)*(uint8_t*)((ptr)+1))


JRESULT jd_prepare (
	JDEC* jd,				/* Blank decompressor object */
	size_t (*infunc)(JDEC*, uint8_t*, size_t),	/* JPEG strem input function */
	void* pool,				/* Working buffer for the decompression session */
	size_t sz_pool,			/* Size of working buffer */
	void* dev				/* I/O device identifier for the session */
)
{
	uint8_t *seg, b;
	uint16_t marker;
	unsigned int n, i, ofs;
	size_t len;
	JRESULT rc;

	memset(jd, 0, sizeof (JDEC));	/* Clear decompression object (this might be a problem if machine's null pointer is not all bits zero) */
	jd->pool = pool;		/* Work memroy */
	jd->sz_pool = sz_pool;	/* Size of given work memory */
	jd->infunc = infunc;	/* Stream input function */
	jd->device = dev;		/* I/O device identifier */

	jd->inbuf = seg = alloc_pool(jd, JD_SZBUF);		/* Allocate stream input buffer */
	if (!seg) return JDR_MEM1;

	ofs = marker = 0;		/* Find SOI marker */
	do {
		if (jd->infunc(jd, seg, 1) != 1) return JDR_INP;	/* Err: SOI was not detected */
		ofs++;
		marker = marker << 8 | seg[0];
	} while (marker != 0xFFD8);

	for (;;) {				/* Parse JPEG segments */
		/* Get a JPEG marker */
		if (jd->infunc(jd, seg, 4) != 4) return JDR_INP;
		marker = LDB_WORD(seg);		/* Marker */
		len = LDB_WORD(seg + 2);	/* Length field */
		if (len <= 2 || (marker >> 8) != 0xFF) return JDR_FMT1;
		len -= 2;			/* Segent content size */
		ofs += 4 + len;		/* Number of bytes loaded */

		switch (marker & 0xFF) {
		case 0xC0:	/* SOF0 (baseline JPEG) */
			if (len > JD_SZBUF) return JDR_MEM2;
			if (jd->infunc(jd, seg, len) != len) return JDR_INP;	/* Load segment data */

			jd->width = LDB_WORD(&seg[3]);		/* Image width in unit of pixel */
			jd->height = LDB_WORD(&seg[1]);		/* Image height in unit of pixel */
			jd->ncomp = seg[5];					/* Number of color components */
			if (jd->ncomp != 3 && jd->ncomp != 1) return JDR_FMT3;	/* Err: Supports only Grayscale and Y/Cb/Cr */

			/* Check each image component */
			for (i = 0; i < jd->ncomp; i++) {
				b = seg[7 + 3 * i];							/* Get sampling factor */
				if (i == 0) {	/* Y component */
					if (b != 0x11 && b != 0x22 && b != 0x21) {	/* Check sampling factor */
						return JDR_FMT3;					/* Err: Supports only 4:4:4, 4:2:0 or 4:2:2 */
					}
					jd->msx = b >> 4; jd->msy = b & 15;		/* Size of MCU [blocks] */
				} else {		/* Cb/Cr component */
					if (b != 0x11) return JDR_FMT3;			/* Err: Sampling factor of Cb/Cr must be 1 */
				}
				jd->qtid[i] = seg[8 + 3 * i];				/* Get dequantizer table ID for this component */
				if (jd->qtid[i] > 3) return JDR_FMT3;		/* Err: Invalid ID */
			}
			break;

		case 0xDD:	/* DRI - Define Restart Interval */
			if (len > JD_SZBUF) return JDR_MEM2;
			if (jd->infunc(jd, seg, len) != len) return JDR_INP;	/* Load segment data */

			jd->nrst = LDB_WORD(seg);	/* Get restart interval (MCUs) */
			break;

		case 0xC4:	/* DHT - Define Huffman Tables */
			if (len > JD_SZBUF) return JDR_MEM2;
			if (jd->infunc(jd, seg, len) != len) return JDR_INP;	/* Load segment data */

			rc = create_huffman_tbl(jd, seg, len);	/* Create huffman tables */
			if (rc) return rc;
			break;

		case 0xDB:	/* DQT - Define Quaitizer Tables */
			if (len > JD_SZBUF) return JDR_MEM2;
			if (jd->infunc(jd, seg, len) != len) return JDR_INP;	/* Load segment data */

			rc = create_qt_tbl(jd, seg, len);	/* Create de-quantizer tables */
			if (rc) return rc;
			break;

		case 0xDA:	/* SOS - Start of Scan */
			if (len > JD_SZBUF) return JDR_MEM2;
			if (jd->infunc(jd, seg, len) != len) return JDR_INP;	/* Load segment data */

			if (!jd->width || !jd->height) return JDR_FMT1;	/* Err: Invalid image size */
			if (seg[0] != jd->ncomp) return JDR_FMT3;		/* Err: Wrong color components */

			/* Check if all tables corresponding to each components have been loaded */
			for (i = 0; i < jd->ncomp; i++) {
				b = seg[2 + 2 * i];	/* Get huffman table ID */
				if (b != 0x00 && b != 0x11)	return JDR_FMT3;	/* Err: Different table number for DC/AC element */
				n = i ? 1 : 0;							/* Component class */
				if (!jd->huffbits[n][0] || !jd->huffbits[n][1]) {	/* Check huffman table for this component */
					return JDR_FMT1;					/* Err: Nnot loaded */
				}
				if (!jd->qttbl[jd->qtid[i]]) {			/* Check dequantizer table for this component */
					return JDR_FMT1;					/* Err: Not loaded */
				}
			}

			/* Allocate working buffer for MCU and pixel output */
			n = jd->msy * jd->msx;						/* Number of Y blocks in the MCU */
			if (!n) return JDR_FMT1;					/* Err: SOF0 has not been loaded */
			len = n * 64 * 2 + 64;						/* Allocate buffer for IDCT and RGB output */
			if (len < 256) len = 256;					/* but at least 256 byte is required for IDCT */
			jd->workbuf = alloc_pool(jd, len);			/* and it may occupy a part of following MCU working buffer for RGB output */
			if (!jd->workbuf) return JDR_MEM1;			/* Err: not enough memory */
			jd->mcubuf = alloc_pool(jd, (n + 2) * 64 * sizeof (jd_yuv_t));	/* Allocate MCU working buffer */
			if (!jd->mcubuf) return JDR_MEM1;			/* Err: not enough memory */

			/* Align stream read offset to JD_SZBUF */
			if (ofs %= JD_SZBUF) {
				jd->dctr = jd->infunc(jd, seg + ofs, (size_t)(JD_SZBUF - ofs));
			}
			jd->dptr = seg + ofs - (JD_FASTDECODE ? 0 : 1);

			return JDR_OK;		/* Initialization succeeded. Ready to decompress the JPEG image. */

		case 0xC1:	/* SOF1 */
		case 0xC2:	/* SOF2 */
		case 0xC3:	/* SOF3 */
		case 0xC5:	/* SOF5 */
		case 0xC6:	/* SOF6 */
		case 0xC7:	/* SOF7 */
		case 0xC9:	/* SOF9 */
		case 0xCA:	/* SOF10 */
		case 0xCB:	/* SOF11 */
		case 0xCD:	/* SOF13 */
		case 0xCE:	/* SOF14 */
		case 0xCF:	/* SOF15 */
		case 0xD9:	/* EOI */
			return JDR_FMT3;	/* Unsuppoted JPEG standard (may be progressive JPEG) */

		default:	/* Unknown segment (comment, exif or etc..) */
			/* Skip segment data (null pointer specifies to remove data from the stream) */
			if (jd->infunc(jd, 0, len) != len) return JDR_INP;
		}
	}
}




/*-----------------------------------------------------------------------*/
/* Start to decompress the JPEG picture                                  */
/*-----------------------------------------------------------------------*/
/* SX-Linux: into jd->px, jd->pw x jd->ph pixels of jd->bpp bytes (3: RGB,
 * 1: grey), which the caller sets after jd_prepare(). rowfunc hears of
 * each finished row of blocks, y0 to y1 - 1, and may stop with 0 */

JRESULT jd_decomp (
	JDEC* jd,								/* Initialized decompression object */
	int (*rowfunc)(JDEC*, unsigned int y0, unsigned int y1),
	uint8_t scale							/* Output de-scaling factor (0 to 3) */
)
{
	unsigned int x, y, mx, my, i, bs, y1;
	uint16_t rst, rsc;
	struct jcomp *c;
	JRESULT rc;


	if (scale > 3) return JDR_PAR;
	jd->scale = scale;
	c = alloc_pool(jd, jd->ncomp * sizeof (*c));
	if (!c) return JDR_MEM1;
	jd->comp = c;
	for (i = 0; i < jd->ncomp; i++) {
		/* a colour block that covers two blocks of Y across or down
		 * keeps twice the detail, as at 1/1 */
		bs = scale;
		if (i && jd->msx * jd->msy > 1 && (bs == 1 || bs == 2)) bs--;
		if (i && jd->bpp == 1) bs = 3;	/* not wanted: the least work */
		comp_tables(c + i, jd->qttbl[jd->qtid[i]], bs);
		c[i].id = i ? 1 : 0;
	}
	memset(jd->workbuf, 0, 64 * sizeof (int32_t));
	colour_tables();

	mx = jd->msx * 8; my = jd->msy * 8;			/* Size of the MCU (pixel) */

	jd->dcv[2] = jd->dcv[1] = jd->dcv[0] = 0;	/* Initialize DC values */
	rst = rsc = 0;

	for (y = 0; y < jd->height; y += my) {		/* Vertical loop of MCUs */
		for (x = 0; x < jd->width; x += mx) {	/* Horizontal loop of MCUs */
			if (jd->nrst && rst++ == jd->nrst) {	/* Process restart interval if enabled */
				rc = restart(jd, rsc++);
				if (rc != JDR_OK) return rc;
				rst = 1;
			}
			rc = do_mcu(jd, x >> scale, y >> scale);
			if (rc != JDR_OK) return rc;
		}
		y1 = (y + my) >> scale;
		if (!rowfunc(jd, y >> scale, y1 < jd->ph ? y1 : jd->ph)) return JDR_INTR;
	}

	return JDR_OK;
}
