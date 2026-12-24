/*
 * format.c - numbers, dates and times as text, and what a typed text means.
 *
 * A format is kept as Excel writes it, "#,##0.00;[Red]-#,##0.00": up to four
 * sections (positive, negative, zero, text), each cut into small pieces once.
 * A date is the number of days since 1899-12-30, as everywhere.
 *
 * Every cell in sight goes through here, so numbers become digits without
 * printf(), and without divisions of 64 bits: the 386 has none.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "format.h"

/* ---------- numbers ---------- */

static const double tens[] = {
	1, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15,
	1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22
};

/* musl's printf() and strtod() need all bits of the coprocessor, which
 * calc_setup() rounds to 53 */
void all_bits(int on)
{
#ifdef __i386__
	static unsigned short was;
	unsigned short w;

	if (on) {
		__asm__ volatile ("fnstcw %0" : "=m" (was));
		w = was | 0x300;
	} else {
		w = was;
	}
	__asm__ volatile ("fldcw %0" : : "m" (w));
#else
	(void)on;
#endif
}

/* v * 10^p */
static double shift10(double v, int p)
{
	for (; p > 22; p -= 22)
		v *= 1e22;
	for (; p < -22; p += 22)
		v /= 1e22;
	return p < 0 ? v / tens[-p] : v * tens[p];
}

/* rounded to a whole number; 0.49999999999999994 counts as a half, since
 * 1.005 * 100 is 100.49999999999999 for the computer and 100.5 for all others */
static double whole(double v)
{
	double w = floor(v), d = v - w;

	return d >= 0.5 - v * 5e-16 ? w + 1 : w;
}

double round_to(double v, int places)
{
	double x = fabs(v), y;

	if (places > 22 || places < -300)
		return places > 0 ? v : 0;
	if (x == 0 || !isfinite(v) || (places >= 0 && x >= 1e15))
		return v;
	if (places == 0) {
		y = whole(x);
	} else if (places > 0) {
		if (x * tens[places] >= 1e15)
			return v;
		y = whole(x * tens[places]) / tens[places];
	} else {
		y = shift10(whole(shift10(x, places)), -places);
	}
	return v < 0 ? -y : y;
}

/* the digits of a whole number under 1e18; how many. 0 has none */
static int digits_of(double v, char *o)
{
	char t[24];
	int n = 0, i;
	double hi = v >= 1e9 ? floor(v / 1e9) : 0;
	u32 lo = (u32)(v - hi * 1e9), h = (u32)hi;

	while (lo || (h && n < 9)) {
		t[n++] = '0' + lo % 10;
		lo /= 10;
	}
	while (h) {
		t[n++] = '0' + h % 10;
		h /= 10;
	}
	for (i = 0; i < n; i++)
		o[i] = t[n - 1 - i];
	o[n] = 0;
	return n;
}

/* the first n digits (up to 15) of v > 0, rounded; what comes back is the
 * exponent of the first one */
static int significant(double v, int n, char *o)
{
	int e, b;
	double x;

	frexp(v, &b);
	e = (int)floor((b - 1) * 0.30102999566398120);	/* or one more */
	if (e < 300 && v >= (e + 1 >= 0 && e < 22 ? tens[e + 1] : pow(10, e + 1)))
		e++;
	if (n - 1 - e > 22 || n - 1 - e < -22) {
		char t[40];

		all_bits(1);
		sprintf(t, "%.*e", n - 1, v);
		all_bits(0);
		o[0] = t[0];
		memcpy(o + 1, t + 2, n - 1);
		o[n] = 0;
		return atoi(strchr(t, 'e') + 1);
	}
	x = whole(shift10(v, n - 1 - e));
	if (x >= tens[n]) {
		x /= 10;
		e++;
	}
	digits_of(x, o);
	return e;
}

int num_text(double v, int digits, char *o)
{
	char d[24], *p = o;
	int n, e, i;

	if (v == 0 || !isfinite(v)) {
		strcpy(o, v == 0 ? "0" : "#NUM!");
		return strlen(o);
	}
	if (v < 0) {
		*p++ = '-';
		v = -v;
	}
	if (v < 1e15 && v == floor(v)) {
		p += digits_of(v, p);
		return p - o;
	}
	if (digits < 15 && v >= tens[digits] && v < 1e15) {
		v = whole(v);			/* its whole part is long enough */
		p += digits_of(v, p);
		return p - o;
	}
	e = significant(v, digits, d);
	for (n = digits; n > 1 && d[n - 1] == '0'; n--)
		;
	if (e >= 15 || e < -5) {
		*p++ = d[0];
		if (n > 1) {
			*p++ = '.';
			memcpy(p, d + 1, n - 1);
			p += n - 1;
		}
		p += sprintf(p, "E%c%02d", e < 0 ? '-' : '+', abs(e));
		return p - o;
	}
	if (e < 0) {
		*p++ = '0';
		*p++ = '.';
		for (i = -1; i > e; i--)
			*p++ = '0';
		memcpy(p, d, n);
		p += n;
	} else {
		for (i = 0; i <= e || i < n; i++) {
			if (i == e + 1)
				*p++ = '.';
			*p++ = i < n ? d[i] : '0';
		}
	}
	*p = 0;
	return p - o;
}

int num_full(double v, char *o)
{
	double w;
	int n = num_text(v, 15, o);

	w = 0;
	read_num(o + (v < 0), o + n, &w);
	if (w == fabs(v) || !isfinite(v))
		return n;
	all_bits(1);
	n = sprintf(o, "%.17g", v);
	all_bits(0);
	return n;
}

int read_num(const char *s, const char *end, double *v)
{
	const char *p = s;
	u32 hi = 0, lo = 0;
	int n = 0, e = 0, any = 0, k, neg;

	/* up to 18 digits in two halves; more don't change anything */
	for (k = 0; p < end; p++) {
		if (*p == '.' && !k) {
			k = 1;
			continue;
		}
		if (*p < '0' || *p > '9')
			break;
		any = 1;
		if (n < 9)
			hi = hi * 10 + (*p - '0');
		else if (n < 18)
			lo = lo * 10 + (*p - '0');
		if (n < 18)
			e -= k;
		else
			e += !k;
		n += n || *p != '0';
	}
	if (!any)
		return 0;
	if (p < end && (*p == 'e' || *p == 'E')) {
		const char *q = p + 1;
		int x = 0;

		neg = q < end && *q == '-';
		if (q < end && (*q == '-' || *q == '+'))
			q++;
		if (q < end && *q >= '0' && *q <= '9') {
			for (; q < end && *q >= '0' && *q <= '9'; q++)
				if (x < 10000)
					x = x * 10 + (*q - '0');
			e += neg ? -x : x;
			p = q;
		}
	}
	if (n > 18)
		n = 18;
	*v = n > 9 ? hi * tens[n - 9] + lo : hi;
	if (*v == 0)
		return p - s;
	if (n <= 15 && e >= -22 && e <= 22) {
		*v = e < 0 ? *v / tens[-e] : *v * tens[e];
	} else {
		char t[64];

		n = p - s < 63 ? p - s : 63;
		memcpy(t, s, n);
		t[n] = 0;
		if (p - s > 63)			/* too long: from its digits */
			sprintf(t, "%u%09uE%d", hi, lo, e);
		all_bits(1);
		*v = strtod(t, NULL);
		all_bits(0);
	}
	return p - s;
}

/* ---------- days ---------- */

double date_make(int y, int m, int d)
{
	int e, c, z;

	y -= m <= 2;
	e = (y >= 0 ? y : y - 399) / 400;
	c = y - e * 400;
	z = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	z += c * 365 + c / 4 - c / 100;
	return e * 146097 + z - 719468 + 25569;
}

void date_of(double v, int *y, int *m, int *d)
{
	int z = (int)floor(v) - 25569 + 719468, e, c, q;

	e = (z >= 0 ? z : z - 146096) / 146097;
	z -= e * 146097;
	c = (z - z / 1460 + z / 36524 - z / 146096) / 365;
	z -= 365 * c + c / 4 - c / 100;
	q = (5 * z + 2) / 153;
	*d = z - (153 * q + 2) / 5 + 1;
	*m = q + (q < 10 ? 3 : -9);
	*y = c + e * 400 + (*m <= 2);
}

int week_day(double v)
{
	int d = ((int)floor(v) + 6) % 7;

	return d < 0 ? d + 7 : d;
}

static const char *const months[] = {
	"January", "February", "March", "April", "May", "June", "July", "August",
	"September", "October", "November", "December"
};
static const char *const weekdays[] = {
	"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"
};

/* ---------- a format's pieces ---------- */

struct nfmt *fmts;
int nfmts;
static int fcap;

static struct piece *add(struct sect *s, int op, int n, int at)
{
	GROW(s->p, s->n, s->cap);
	s->p[s->n] = (struct piece){ op, n, at };
	return &s->p[s->n++];
}

static void add_lit(struct sect *s, int at, int n)
{
	struct piece *q = s->n ? &s->p[s->n - 1] : NULL;

	if (q && q->op == P_LIT && q->at + q->n == at && q->n + n < 255)
		q->n += n;
	else
		add(s, P_LIT, n, at);
}

static int run(const char *s, int c)
{
	int n = 0;

	while ((s[n] | 32) == (c | 32) || s[n] == c)
		n++;
	return n;
}

/* [Red], [>=100], [h], [$EUR-409] */
static int bracket(struct sect *s, const char *code, int i)
{
	static const struct { const char *name; int rgb; } colours[] = {
		{ "Black", 0 }, { "Blue", 0x0000FF }, { "Cyan", 0x00FFFF }, { "Green", 0x008000 },
		{ "Magenta", 0xFF00FF }, { "Red", 0xFF0000 }, { "White", 0xFFFFFF },
		{ "Yellow", 0xFFFF00 }
	};
	const char *p = code + i + 1, *e = strchr(p, ']');
	int n, k;

	if (!e)
		return 0;
	n = e - p;
	if (*p == '$') {			/* a currency, and whose */
		for (k = 1; k < n && p[k] != '-'; k++)
			;
		if (k > 1)
			add_lit(s, i + 2, k - 1);
	} else if (*p == '<' || *p == '>' || *p == '=') {
		s->cond = *p == '=' ? T_EQ : *p == '<' ? T_LT : T_GT;
		p++;
		if (*p == '=') {
			s->cond++;
			p++;
		} else if (*p == '>') {
			s->cond = T_NE;
			p++;
		}
		k = *p == '-';
		read_num(p + k, e, &s->than);
		if (k)
			s->than = -s->than;
	} else if (n && run(p, *p) == n && strchr("hms", *p | 32)) {
		k = *p | 32;
		add(s, k == 'h' ? P_HOURS : k == 'm' ? P_MINS : P_SECS, n, 0);
		s->date = 1;
	} else {
		for (k = 0; k < 8; k++)
			if (!strncasecmp(p, colours[k].name, n) && !colours[k].name[n])
				s->colour = colours[k].rgb;
	}
	return n + 2;
}

/* one section, from i; where the next one is */
static int cut_section(struct sect *s, const char *c, int i)
{
	int point = 0, k, last = -1;	/* last: the piece of the last digit */

	s->colour = NO_COLOUR;
	while (c[i] && c[i] != ';') {
		int ch = c[i];

		if (ch == '"') {
			for (k = i + 1; c[k] && c[k] != '"'; k++)
				;
			if (k > i + 1)
				add_lit(s, i + 1, k - i - 1);
			i = c[k] ? k + 1 : k;
			continue;
		}
		if (ch == '\\' && c[i + 1]) {
			const char *q = c + i + 1;

			u8_get(&q, c + strlen(c));
			add_lit(s, i + 1, q - (c + i + 1));
			i = q - c;
			continue;
		}
		if ((ch == '_' || ch == '*') && c[i + 1]) {
			const char *q = c + i + 1;

			u8_get(&q, c + strlen(c));
			if (ch == '_')
				add(s, P_LIT, 0, 0);	/* a space */
			i = q - c;
			continue;
		}
		if (ch == '[' && (k = bracket(s, c, i))) {
			i += k;
			continue;
		}
		if (!strncasecmp(c + i, "General", 7)) {
			add(s, P_GENERAL, 0, 0);
			i += 7;
			continue;
		}
		if (!strncasecmp(c + i, "AM/PM", 5) || !strncasecmp(c + i, "A/P", 3)) {
			k = (c[i + 1] | 32) == 'm' ? 5 : 3;
			add(s, P_AMPM, k, i);
			s->am = s->date = 1;
			i += k;
			continue;
		}
		switch (ch) {
		case '0':
		case '#':
		case '?':
			if (s->date) {		/* tenths of seconds */
				k = run(c + i, '0');
				k = k ? k : 1;
				if (s->n && s->p[s->n - 1].op == P_POINT) {
					s->p[s->n - 1].op = P_TENTH;
					s->p[s->n - 1].n = k;
					s->tenths = k;
				}
				i += k;
				continue;
			}
			add(s, point ? P_DEC : P_INT, ch, 0);
			last = s->n;
			if (point)
				s->nd++;
			else
				s->ni++;
			i++;
			continue;
		case '.':
			add(s, P_POINT, 0, i++);
			if (!s->date)
				point = 1;
			continue;
		case ',':
			/* between digits, or after the last: in thousands */
			if (last < 0) {
				add_lit(s, i++, 1);
			} else {
				k = run(c + i, ',');
				if (strchr("0#?", c[i + k]) && c[i + k])
					s->commas = 1;
				else
					s->thousands += k;
				i += k;
			}
			continue;
		case '%':
			add(s, P_PCT, 1, i++);
			s->pct++;
			continue;
		case 'E':
		case 'e':
			if (last >= 0 && (c[i + 1] == '+' || c[i + 1] == '-')) {
				k = i + 2;
				while (c[k] == '0' || c[k] == '#' || c[k] == '?')
					k++;
				add(s, P_EXP, k - i - 2, c[i + 1] == '+');
				s->exp = 1;
				i = k;
				continue;
			}
			break;
		case '/':
			if (last == s->n && last >= 0 && strchr("0#?123456789", c[i + 1]) && c[i + 1]) {
				int m = 0, below = 0;

				/* the digits before it are the fraction's */
				while (s->n && s->p[s->n - 1].op == P_INT) {
					s->n--;
					s->ni--;
				}
				for (i++; c[i] && strchr("0#?123456789", c[i]); i++, m++)
					if (c[i] >= '0' && c[i] <= '9')
						below = below * 10 + (c[i] - '0');
				add(s, P_FRACTION, m > 4 ? 4 : m, below < 10000 ? below : 0);
				continue;
			}
			break;
		case '@':
			add(s, P_TEXT, 0, i++);
			continue;
		case 'y': case 'Y':
		case 'm': case 'M':
		case 'd': case 'D':
		case 'h': case 'H':
		case 's': case 'S': {
			static const char *const l = "ymdhs";
			int q = strchr(l, ch | 32) - l;

			k = run(c + i, ch);
			add(s, P_YEAR + q, k, 0);
			if (q == 3)
				s->p[s->n - 1].op = P_HOUR;
			else if (q == 4)
				s->p[s->n - 1].op = P_SEC;
			s->date = 1;
			i += k;
			continue;
		}
		}
		{
			const char *q = c + i;

			u8_get(&q, c + strlen(c));
			add_lit(s, i, q - (c + i));
			i = q - c;
		}
	}
	/* is m a month, or minutes: beside hours or seconds */
	for (k = 0; k < s->n; k++) {
		int a = 0, b = 0, j;

		if (s->p[k].op != P_MONTH || s->p[k].n > 2)
			continue;
		for (j = k - 1; j >= 0 && !a; j--)
			if (s->p[j].op >= P_YEAR)
				a = s->p[j].op;
		for (j = k + 1; j < s->n && !b; j++)
			if (s->p[j].op >= P_YEAR && s->p[j].op != P_AMPM)
				b = s->p[j].op;
		if (a == P_HOUR || a == P_HOURS || b == P_SEC || b == P_SECS)
			s->p[k].op = P_MIN;
	}
	return i;
}

int fmt_id(const char *code)
{
	struct nfmt *f;
	struct sect *s;
	int i, k, day = 0, hour = 0;
	static int last;

	if (last < nfmts && !strcmp(fmts[last].code, code))
		return last;
	for (i = 0; i < nfmts; i++)
		if (!strcmp(fmts[i].code, code))
			return last = i;
	if (nfmts > 5000)
		return 0;
	GROW(fmts, nfmts, fcap);
	f = &fmts[nfmts];
	memset(f, 0, sizeof(*f));
	f->code = xstrdup(code);
	f->sect = xalloc(4 * sizeof(*f->sect));
	for (i = 0; f->nsect < 4; ) {
		i = cut_section(&f->sect[f->nsect++], f->code, i);
		if (f->code[i] != ';')
			break;
		i++;
	}
	s = &f->sect[0];
	f->kind = K_NUMBER;
	for (i = 0; i < s->n; i++) {
		const struct piece *p = &s->p[i];

		switch (p->op) {
		case P_GENERAL: f->kind = K_GENERAL; break;
		case P_TEXT: f->kind = K_TEXT; break;
		case P_FRACTION: f->kind = K_FRACTION; break;
		case P_LIT:
			for (k = 0; k < p->n; k++) {
				const char *q = f->code + p->at + k;

				if (*q == '$' || !strncmp(q, "\xE2\x82\xAC", 3) ||
				    !strncmp(q, "\xC2\xA3", 2) || !strncmp(q, "\xC2\xA5", 2))
					f->kind = K_MONEY;
			}
			break;
		case P_YEAR: case P_MONTH: case P_DAY: day = 1; break;
		default:
			if (p->op >= P_HOUR && p->op <= P_SECS)
				hour = 1;
		}
	}
	if (s->pct)
		f->kind = K_PERCENT;
	if (s->exp)
		f->kind = K_SCI;
	if (day || hour)
		f->kind = day && hour ? K_DATETIME : day ? K_DATE : K_TIME;
	return last = nfmts++;
}

/* ---------- a number in a format ---------- */

struct out {
	char *o;
	int n, size;
};

static void put(struct out *q, const char *s, int n)
{
	if (n > q->size - 1 - q->n)
		n = q->size - 1 - q->n;
	memcpy(q->o + q->n, s, n);
	q->n += n;
}

static void put_c(struct out *q, int c)
{
	if (q->n < q->size - 1)
		q->o[q->n++] = c;
}

static void put_n(struct out *q, int v, int least)
{
	char t[16];
	int i = 0;

	do
		t[i++] = '0' + v % 10;
	while ((v /= 10) && i < 12);
	while (i < least && i < 15)
		t[i++] = '0';
	while (i)
		put_c(q, t[--i]);
}

static void put_lit(struct out *q, const struct piece *p, const char *code)
{
	if (p->n)
		put(q, code + p->at, p->n);
	else
		put_c(q, ' ');
}

static void put_date(struct out *q, const struct sect *s, const char *code, double v)
{
	int y = 0, mo = 0, d = 0, i;
	double day, sec, part;
	int hour, min, se;

	/* rounded to what is shown of a second */
	part = tens[s->tenths > 6 ? 6 : s->tenths];
	day = floor(v);
	sec = floor((v - day) * 86400 * part + 0.5 + 1e-5) / part;
	if (sec >= 86400) {
		sec -= 86400;
		day++;
	}
	if (day < -600000 || day > 2958465 + 1) {
		put(q, "#####", 5);
		return;
	}
	se = (int)sec;
	hour = se / 3600;
	min = se / 60 % 60;
	date_of(day, &y, &mo, &d);
	for (i = 0; i < s->n; i++) {
		const struct piece *p = &s->p[i];

		switch (p->op) {
		case P_LIT: put_lit(q, p, code); break;
		case P_POINT: put_c(q, '.'); break;
		case P_YEAR:
			if (p->n <= 2)
				put_n(q, y % 100, 2);
			else
				put_n(q, y, 4);
			break;
		case P_MONTH:
			if (p->n >= 3)
				put(q, months[mo - 1], p->n == 4 ? (int)strlen(months[mo - 1]) :
				    p->n == 3 ? 3 : 1);
			else
				put_n(q, mo, p->n);
			break;
		case P_DAY:
			if (p->n >= 3) {
				const char *w = weekdays[week_day(day)];

				put(q, w, p->n == 3 ? 3 : (int)strlen(w));
			} else {
				put_n(q, d, p->n);
			}
			break;
		case P_HOUR:
			put_n(q, s->am ? (hour + 11) % 12 + 1 : hour, p->n > 2 ? 2 : p->n);
			break;
		case P_MIN: put_n(q, min, p->n); break;
		case P_SEC: put_n(q, se % 60, p->n > 2 ? 2 : p->n); break;
		case P_AMPM:
			if (p->n == 5)
				put(q, hour < 12 ? "AM" : "PM", 2);
			else
				put_c(q, hour < 12 ? 'A' : 'P');
			break;
		case P_TENTH:
			put_c(q, '.');
			put_n(q, (int)((sec - se) * tens[p->n > 6 ? 6 : p->n] + 0.5), p->n);
			break;
		case P_HOURS:
		case P_MINS:
		case P_SECS: {
			double t = floor(day * (p->op == P_HOURS ? 24 : p->op == P_MINS ? 1440 : 86400) +
				se / (p->op == P_HOURS ? 3600 : p->op == P_MINS ? 60 : 1));

			if (t < 0) {
				put_c(q, '-');
				t = -t;
			}
			put_n(q, t < 2e9 ? (int)t : 0, p->n);
			break;
		}
		}
	}
}

/* v > 0 as whole and a/b with b up to so many digits */
static void fraction(double v, int digits, int below, int *a, int *b)
{
	double x = v;
	int most = (int)tens[digits] - 1;
	int p0 = 0, q0 = 1, p1 = 1, q1 = 0;

	if (below) {
		*b = below;
		*a = (int)whole(v * below);
		return;
	}
	for (;;) {				/* a continued fraction */
		int k = x < 1e6 ? (int)floor(x + 1e-9) : 1000000, p, q;

		p = k * p1 + p0;
		q = k * q1 + q0;
		if (q > most) {
			/* the nearest between the two */
			int j = (most - q0) / q1;

			p = j * p1 + p0;
			q = j * q1 + q0;
			if (q > 0 && fabs((double)p / q - v) < fabs((double)p1 / q1 - v)) {
				p1 = p;
				q1 = q;
			}
			break;
		}
		p0 = p1;
		q0 = q1;
		p1 = p;
		q1 = q;
		if (fabs((double)p / q - v) < 1e-10 || x - k < 1e-9)
			break;
		x = 1 / (x - k);
	}
	*a = p1;
	*b = q1;
}

/* v >= 0; sign: it had one, which the format doesn't say itself */
static void put_number(struct out *q, const struct sect *s, const char *code, double v, int sign)
{
	char d[360], dec[24] = "", *p = d;
	int n, i, left, e = 0, point = 0, nd = s->nd > 20 ? 20 : s->nd, last, a = 0, b = 0, start = q->n;

	for (i = 0; i < s->pct; i++)
		v *= 100;
	for (i = 0; i < s->thousands; i++)
		v /= 1000;
	if (s->exp && v > 0) {
		e = significant(v, 15, d);
		if (s->ni > 1)			/* its steps, 1000 for ##0 */
			e -= ((e % s->ni) + s->ni) % s->ni;
		v = shift10(v, -e);
		if (round_to(v, nd) >= shift10(1, s->ni ? s->ni : 1)) {
			e += s->ni ? s->ni : 1;
			v = shift10(v, -(s->ni ? s->ni : 1));
		}
	}
	for (i = 0; i < s->n; i++)
		if (s->p[i].op == P_FRACTION) {
			double w = s->ni ? floor(v) : 0;

			fraction(v - w, s->p[i].n, s->p[i].at, &a, &b);
			if (a == b && s->ni) {
				w++;
				a = 0;
			}
			v = w;
		}
	/* the digits before the point and after it */
	if (v < 1e15) {
		double w = floor(v), f = v - w;
		int k = nd > 15 ? 15 : nd;

		if (v * tens[k] < 9e15) {
			f = whole(v * tens[k]);
			w = floor(f / tens[k]);
			f -= w * tens[k];
		} else {
			f = whole(f * tens[k]);
			if (f >= tens[k]) {
				f -= tens[k];
				w++;
			}
		}
		n = digits_of(w, d);
		if (nd) {
			int m = digits_of(f, dec);

			memmove(dec + k - m, dec, m);
			memset(dec, '0', k - m);
			memset(dec + k, '0', nd - k);
			dec[nd] = 0;
		}
	} else {
		all_bits(1);
		n = snprintf(d, sizeof(d), "%.0f", v);
		all_bits(0);
		/* 15 digits are all that it knows */
		for (i = 15; i < n; i++)
			d[i] = '0';
		memset(dec, '0', nd);
		dec[nd] = 0;
	}
	if (sign) {
		/* not for one that is shown as 0 */
		int zero = !n && !a;

		for (i = 0; i < nd; i++)
			zero &= dec[i] == '0';
		if (!zero || s->exp)
			put_c(q, '-');
	}
	for (last = nd; last > 0 && dec[last - 1] == '0'; last--)
		;
	left = s->ni;
	for (i = 0; i < s->n; i++) {
		const struct piece *t = &s->p[i];

		switch (t->op) {
		case P_LIT: put_lit(q, t, code); break;
		case P_INT:
			/* the first place takes all digits that are too many */
			do {
				int have = n >= left && n > 0;

				if (have) {
					put_c(q, *p++);
					n--;
				} else if (t->n == '0') {
					put_c(q, '0');
				} else if (t->n == '?') {
					put_c(q, ' ');
				}
				if (s->commas && (have || t->n == '0')) {
					int k = have ? n : left - 1;

					if (k && k % 3 == 0)
						put_c(q, ',');
				}
			} while (n >= left);
			left--;
			break;
		case P_POINT:
			if (!s->ni)		/* .00: what is before it anyway */
				while (n) {
					put_c(q, *p++);
					n--;
				}
			put_c(q, '.');
			break;
		case P_DEC:
			if (point < nd && (point < last || t->n == '0'))
				put_c(q, dec[point]);
			else if (t->n == '?')
				put_c(q, ' ');
			point++;
			break;
		case P_PCT: put_c(q, '%'); break;
		case P_EXP:
			put_c(q, 'E');
			if (e < 0 || t->at)
				put_c(q, e < 0 ? '-' : '+');
			put_n(q, abs(e), t->n);
			break;
		case P_GENERAL: {
			char g[40];

			put(q, g, num_text(v, 10, g));
			break;
		}
		case P_FRACTION: {
			char g[40];
			int k;

			if (!a && s->ni) {	/* room for what would be there */
				for (k = 0; k < 2 * t->n + 1; k++)
					put_c(q, ' ');
				break;
			}
			if (s->ni && v == 0 && q->n > start) {
				/* a # that shows nothing, and its space */
				int m = q->n;

				while (m > start && q->o[m - 1] == ' ')
					m--;
				if (m == start || (m == start + 1 && q->o[start] == '-'))
					q->n = m;
			}
			sprintf(g, "%*d/%-*d", t->n, a, t->n, b);
			put(q, g, strlen(g));
			break;
		}
		}
	}
}

static int cond_fits(const struct sect *s, double v)
{
	switch (s->cond) {
	case T_EQ: return v == s->than;
	case T_NE: return v != s->than;
	case T_LT: return v < s->than;
	case T_LE: return v <= s->than;
	case T_GT: return v > s->than;
	case T_GE: return v >= s->than;
	}
	return 1;
}

int fmt_num(int fmt, double v, char *o, int size, int *colour)
{
	const struct nfmt *f = &fmts[fmt];
	const struct sect *s = &f->sect[0];
	struct out q = { o, 0, size };
	int k = 0, sign = v < 0, n = f->nsect > 3 ? 3 : f->nsect;

	if (!isfinite(v)) {
		snprintf(o, size, "#NUM!");
		return strlen(o);
	}
	if (fmt == 0) {
		char t[40];

		n = num_text(v, 10, t);
		snprintf(o, size, "%s", t);
		return n < size ? n : size - 1;
	}
	if (n > 1 && f->sect[n - 1].n && f->sect[n - 1].p[0].op == P_TEXT)
		n--;			/* the last one is for text */
	if (s->cond || (n > 1 && f->sect[1].cond)) {
		for (k = 0; k < n - 1 && !(f->sect[k].cond ? cond_fits(&f->sect[k], v) : k == 0 ? v > 0 : v < 0); k++)
			;
		s = &f->sect[k];
		/* a section for negative numbers has its own sign */
		if (s->cond >= T_LT && s->cond <= T_LE && s->than <= 0)
			sign = 0;
		else if (k == 1 && !s->cond && f->sect[0].cond >= T_GT && f->sect[0].than <= 0)
			sign = 0;
	} else if (v < 0 && n > 1) {
		s = &f->sect[1];
		sign = 0;
	} else if (v == 0 && n > 2) {
		s = &f->sect[2];
	}
	if (colour && s->colour != NO_COLOUR)
		*colour = s->colour;
	if (s->date) {
		put_date(&q, s, f->code, v);
	} else {
		for (k = 0; k < s->n; k++)
			if (s->p[k].op == P_TEXT) {	/* a number in a text's format */
				char t[40];

				n = num_text(v, 15, t);
				put(&q, t, n);
				o[q.n] = 0;
				return q.n;
			}
		put_number(&q, s, f->code, fabs(v), sign);
	}
	o[q.n] = 0;
	return q.n;
}

int fmt_text(int fmt, const char *t, char *o, int size)
{
	const struct nfmt *f = &fmts[fmt];
	const struct sect *s = &f->sect[f->nsect - 1];
	struct out q = { o, 0, size };
	int i, has = 0;

	for (i = 0; i < s->n; i++)
		has |= s->p[i].op == P_TEXT;
	if ((has && s->n > 1) || f->nsect == 4) {
		for (i = 0; i < s->n; i++)
			if (s->p[i].op == P_LIT)
				put_lit(&q, &s->p[i], f->code);
			else if (s->p[i].op == P_TEXT)
				put(&q, t, strlen(t));
	} else {
		put(&q, t, strlen(t));
	}
	while (q.n > 0 && q.n == size - 1 && (o[q.n - 1] & 0xC0) == 0x80)
		q.n--;				/* not half a letter */
	o[q.n] = 0;
	return q.n;
}

int fmt_places(int fmt)
{
	const struct sect *s = &fmts[fmt].sect[0];

	return s->ni || s->nd ? s->nd : -1;
}

/* a digit or point that isn't in quotes or brackets */
int fmt_with(int fmt, int places)
{
	const char *c = fmts[fmt].code;
	struct buf b = { 0 };
	int i = 0, k, id;

	if (fmt == 0 || fmt_places(fmt) < 0)
		c = "0";
	while (c[i]) {
		int from = i;

		if (c[i] == '"' || c[i] == '[') {
			const char *e = strchr(c + i + 1, c[i] == '"' ? '"' : ']');

			i = e ? e - c + 1 : (int)strlen(c);
		} else if ((c[i] == '\\' || c[i] == '_' || c[i] == '*') && c[i + 1]) {
			i += 2;
		} else if (strchr("0#?", c[i])) {
			/* all of the digits before the point, then new ones after it */
			while (c[i] && strchr("0#?,", c[i]))
				i++;
			while (c[i - 1] == ',')
				i--;
			buf_add(&b, c + from, i - from);
			if (places > 0)
				buf_add(&b, ".", 1);
			for (k = 0; k < places; k++)
				buf_add(&b, "0", 1);
			if (c[i] == '.')
				for (i++; c[i] && strchr("0#?", c[i]); i++)
					;
			/* what follows an E isn't the number's */
			if ((c[i] | 32) == 'e') {
				from = i++;
				while (c[i] && strchr("+-0#?", c[i]))
					i++;
				buf_add(&b, c + from, i - from);
			}
			continue;
		} else {
			i++;
		}
		buf_add(&b, c + from, i - from);
	}
	id = fmt_id(b.s ? b.s : "General");
	buf_free(&b);
	return id;
}

/* ---------- what was typed ---------- */

static int digits(const char **p, int *n)
{
	const char *s = *p;
	int v = 0;

	while (*s >= '0' && *s <= '9' && s - *p < 9)
		v = v * 10 + (*s++ - '0');
	*n = s - *p;
	*p = s;
	return v;
}

static int month_name(const char **p)
{
	int i, n;

	for (n = 0; ((*p)[n] | 32) >= 'a' && ((*p)[n] | 32) <= 'z'; n++)
		;
	if (n < 3)
		return 0;
	for (i = 0; i < 12; i++)
		if (!strncasecmp(*p, months[i], n) && n <= (int)strlen(months[i])) {
			*p += n + ((*p)[n] == '.');
			return i + 1;
		}
	return 0;
}

static int year_of(int y, int n)
{
	return n > 2 ? y : y < 30 ? 2000 + y : 1900 + y;
}

/* 14:05, 14:05:30.5, 2:05 PM, 2 PM */
static int read_time(const char **s, double *v, const char **fmt)
{
	const char *p = *s;
	int n, h, m = 0, sec = 0, ap = 0;
	double part = 0;

	h = digits(&p, &n);
	if (!n || n > 5)
		return 0;
	*fmt = "h:mm";
	if (*p == ':') {
		p++;
		m = digits(&p, &n);
		if (!n || n > 2 || m > 59)
			return 0;
		if (*p == ':') {
			p++;
			sec = digits(&p, &n);
			if (!n || n > 2 || sec > 59)
				return 0;
			*fmt = "h:mm:ss";
			if (*p == '.') {
				n = read_num(p, p + strlen(p), &part);
				p += n;
			}
		}
		n = 2;
	} else {
		n = 1;
	}
	{
		const char *q = p;

		while (*q == ' ')
			q++;
		if ((*q | 32) == 'a' || (*q | 32) == 'p') {
			ap = (*q | 32) == 'a' ? 1 : 2;
			q++;
			if ((*q | 32) == 'm')
				q++;
			p = q;
		}
	}
	if (ap) {
		if (h < 1 || h > 12)
			return 0;
		h = h % 12 + (ap == 2 ? 12 : 0);
		*fmt = **fmt && (*fmt)[4] ? "h:mm:ss AM/PM" : "h:mm AM/PM";
	} else if (n == 1) {
		return 0;
	}
	if (h > 23)
		*fmt = "[h]:mm:ss";
	*v = (h * 3600.0 + m * 60 + sec + part) / 86400;
	*s = p;
	return 1;
}

int read_date(const char *s, double *v, int *fmt)
{
	const char *p = s, *f = NULL, *tf = NULL, *q;
	int a, b, c, n, k, y = 0, m = 0, d = 0;
	char t[60];
	double time = 0;

	while (*p == ' ')
		p++;
	q = p;
	if (read_time(&p, &time, &tf)) {
		while (*p == ' ')
			p++;
		if (*p)
			return 0;
		*v = time;
		if (fmt)
			*fmt = fmt_id(tf);
		return 1;
	}
	p = q;
	tf = NULL;
	time = 0;
	if (*p >= '0' && *p <= '9') {
		a = digits(&p, &n);
		if (*p == '-' && n == 4) {
			p++;
			y = a;
			m = digits(&p, &n);
			if (!n || n > 2 || *p++ != '-')
				return 0;
			d = digits(&p, &n);
			f = "yyyy-mm-dd";
		} else if (*p == '/' && n <= 2) {
			p++;
			b = digits(&p, &n);
			if (!n || n > 2)
				return 0;
			m = a;
			d = b;
			if (*p == '/') {
				p++;
				c = digits(&p, &n);
				if (n != 2 && n != 4)
					return 0;
				y = year_of(c, n);
				f = n == 4 ? "m/d/yyyy" : "m/d/yy";
			} else {
				date_of(0, &y, &k, &k);
				f = "m/d";
			}
			if (m > 12 && d <= 12) {	/* 24/12/2026 */
				k = m;
				m = d;
				d = k;
				f = "d/m/yyyy";
			}
			if (f[3] == 0)
				y = 0;
		} else if (*p == '.' && n <= 2) {
			p++;
			b = digits(&p, &n);
			if (!n || n > 2 || *p++ != '.')
				return 0;
			c = digits(&p, &n);
			if (n != 2 && n != 4)
				return 0;
			d = a;
			m = b;
			y = year_of(c, n);
			f = "dd.mm.yyyy";
		} else if ((*p == ' ' || *p == '-') && n <= 2) {
			int dash = *p == '-';

			p++;
			d = a;
			m = month_name(&p);
			if (!m)
				return 0;
			f = dash ? "d-mmm" : "d mmm";
			if ((*p == ' ' || *p == '-' || *p == ',') && p[1]) {
				q = p;
				while (*p == ' ' || *p == '-' || *p == ',')
					p++;
				c = digits(&p, &n);
				if (n == 2 || n == 4) {
					y = year_of(c, n);
					f = dash ? "d-mmm-yy" : "d mmm yyyy";
				} else {
					p = q;
				}
			}
		} else {
			return 0;
		}
	} else {
		m = month_name(&p);
		if (!m || (*p != ' ' && *p != '-'))
			return 0;
		p++;
		a = digits(&p, &n);
		if (n == 4) {
			y = a;
			d = 1;
			f = "mmm yyyy";
		} else if (n == 1 || n == 2) {
			d = a;
			f = "mmm d";
			if (*p == ',' || *p == ' ') {
				q = p;
				while (*p == ',' || *p == ' ')
					p++;
				c = digits(&p, &n);
				if (n == 4) {
					y = c;
					f = "mmm d, yyyy";
				} else {
					p = q;
				}
			}
		} else {
			return 0;
		}
	}
	if (!y) {				/* this year */
		date_of(seconds_now(), &y, &k, &k);
	}
	if (m < 1 || m > 12 || d < 1 || d > 31 || y < 100 || y > 9999)
		return 0;
	*v = date_make(y, m, d);
	date_of(*v, &a, &b, &c);
	if (c != d)
		return 0;			/* the 30th of February */
	if (*p == 'T' || *p == ' ') {
		while (*p == ' ' || *p == 'T')
			p++;
		if (*p) {
			if (!read_time(&p, &time, &tf))
				return 0;
			if (*p == 'Z')
				p++;
			*v += time;
		}
	}
	while (*p == ' ')
		p++;
	if (*p)
		return 0;
	if (fmt) {
		snprintf(t, sizeof(t), tf ? "%s %s" : "%s%s", f, tf ? tf : "");
		*fmt = fmt_id(t);
	}
	return 1;
}

int read_input(const char *s, double *v, int *fmt)
{
	const char *p = s, *q, *end;
	int neg = 0, open = 0, money = 0, pct = 0, commas = 0, places = 0, n, c;
	char t[48];

	*fmt = -1;
	while (*p == ' ')
		p++;
	c = (uchar)*p;
	if (!c)
		return C_STR;
	if (c == '#') {
		end = p + strlen(p);
		n = err_of(p, end - p);
		if (n) {
			*v = n;
			return C_ERR;
		}
		return C_STR;
	}
	if ((c | 32) >= 'a' && (c | 32) <= 'z') {
		if (!strcasecmp(p, "TRUE") || !strcasecmp(p, "FALSE")) {
			*v = (c | 32) == 't';
			return C_BOOL;
		}
		return read_date(p, v, fmt) ? C_NUM : C_STR;
	}
	q = p;
	for (;; p++) {
		if (*p == '-' && !neg)
			neg = 1;
		else if (*p == '+' && p == q)
			;
		else if (*p == '(' && !open)
			open = 1;
		else if (*p == '$' && !money)
			money = 1;
		else if (!strncmp(p, "\xE2\x82\xAC", 3) && !money)
			money = 2, p += 2;
		else if (!strncmp(p, "\xC2\xA3", 2) && !money)
			money = 3, p++;
		else if (*p != ' ' || p == q)
			break;
	}
	/* the number, its commas left out: 1,234.5 */
	n = 0;
	end = p;
	if ((*p >= '0' && *p <= '9') || (*p == '.' && p[1] >= '0' && p[1] <= '9')) {
		int since = 0, first = 1, point = 0;

		for (; n < 40; p++) {
			if (*p >= '0' && *p <= '9') {
				t[n++] = *p;
				since++;
				places += point;
			} else if (*p == ',' && !point) {
				if ((first && since > 3) || (!first && since != 3) || !since)
					return C_STR;
				first = since = 0;
				commas = 1;
			} else if (*p == '.' && !point) {
				if (commas && since != 3)
					return C_STR;
				t[n++] = '.';
				point = 1;
			} else {
				break;
			}
		}
		if (commas && !point && since != 3)
			return C_STR;
		t[n] = 0;
		if (n >= 40) {
			/* a long one: as it is */
			n = read_num(end, end + strlen(end), v);
			p = end + n;
			commas = 0;
		} else if ((*p == 'e' || *p == 'E') && !commas) {
			n = read_num(end, end + strlen(end), v);
			p = end + n;
			commas = -1;
		} else {
			read_num(t, t + n, v);
		}
		end = p;
		if (!open && !money && !commas && *p == ' ' && p[1] >= '1' && p[1] <= '9') {
			/* 1 1/2 */
			int a, b, k;

			q = p + 1;
			a = digits(&q, &k);
			if (*q == '/') {
				q++;
				b = digits(&q, &k);
				if (k && b && k < 4 && !*q) {
					*v += (double)a / b;
					if (neg)
						*v = -*v;
					*fmt = fmt_id(k > 1 ? "# ?\?/?\?" : "# ?/?");
					return C_NUM;
				}
			}
		}
		for (;; p++) {
			if (*p == '%' && !pct)
				pct = 1;
			else if (*p == ')' && open == 1)
				open = 2;
			else if (!strncmp(p, "\xE2\x82\xAC", 3) && !money)
				money = 4, p += 2;
			else if (*p != ' ')
				break;
		}
		if (!*p && open != 1 && !(open && neg)) {
			if (neg || open)
				*v = -*v;
			if (*v == 0)
				*v = 0;
			if (!isfinite(*v))
				return C_STR;
			if (pct) {
				*v /= 100;
				*fmt = fmt_id(places ? "0.00%" : "0%");
			} else if (money) {
				static const char *const sign[] = { "", "[$$-409]", "[$\xE2\x82\xAC-2]",
					"[$\xC2\xA3-809]", "" };
				char f[80];
				const char *g = places ? "#,##0.00" : "#,##0";
				const char *z = money == 4 ? " [$\xE2\x82\xAC-407]" : "";

				snprintf(f, sizeof(f), "%s%s%s;-%s%s%s", sign[money], g, z,
					 sign[money], g, z);
				*fmt = fmt_id(f);
			} else if (commas > 0) {
				*fmt = fmt_id(places ? "#,##0.00" : "#,##0");
			} else if (commas < 0) {
				*fmt = fmt_id("0.00E+00");
			}
			return C_NUM;
		}
	}
	if (neg || open || money || !strpbrk(end, "/-:.apAP "))
		return C_STR;
	return read_date(s, v, fmt) ? C_NUM : C_STR;
}

/* ---------- a cell ---------- */

int num_edit(double v, int fmt, char *o)
{
	int kind = fmts[fmt].kind, n;

	if (kind == K_PERCENT) {
		n = num_text(round_to(v * 100, 13), 15, o);
		strcpy(o + n, "%");
		return n + 1;
	}
	if (kind >= K_DATE && kind <= K_DATETIME && v >= 0 && v < 2958466) {
		static int id[5];
		double s = (v - floor(v)) * 86400;
		int odd = fabs(s - floor(s + 0.5)) > 1e-3, t = (int)floor(s + 0.5);

		if (!id[0]) {
			id[0] = fmt_id("yyyy-mm-dd");
			id[1] = fmt_id("yyyy-mm-dd hh:mm:ss");
			id[2] = fmt_id("[h]:mm:ss");
			id[3] = fmt_id("yyyy-mm-dd hh:mm");
			id[4] = fmt_id("[h]:mm");
		}
		if (!odd)
			return fmt_num(kind == K_TIME ? id[t % 60 ? 2 : 4] : !t ? id[0] :
				       id[t % 60 ? 1 : 3], v, o, 40, NULL);
	}
	return num_text(v, 15, o);
}

int cell_text(const struct sheet *s, int row, int col, char *o, int size)
{
	const struct cell *c = cell_at(s, row, col);
	int type, err = 0, fmt;
	double v = 0;
	struct str *t = NULL;

	o[0] = 0;
	if (!c || c->type == C_NONE)
		return 0;
	fmt = xfs[c->style].fmt;
	type = value_of(c, &v, &t, &err);
	switch (type) {
	case C_NUM:
		return fmt_num(fmt, v, o, size, NULL);
	case C_STR:
		return fmt_text(fmt, t->s, o, size);
	case C_BOOL:
		return snprintf(o, size, "%s", v ? "TRUE" : "FALSE");
	case C_ERR:
		return snprintf(o, size, "%s", err_name[err]);
	}
	return 0;
}

void cell_edit(const struct sheet *s, int row, int col, struct buf *o)
{
	const struct cell *c = cell_at(s, row, col);
	char t[64];
	double v;
	int k;

	buf_add(o, "", 0);
	if (!c)
		return;
	switch (c->type) {
	case C_NUM:
		buf_add(o, t, num_edit(c->v, xfs[c->style].fmt, t));
		break;
	case C_BOOL:
		buf_add(o, c->v ? "TRUE" : "FALSE", -1);
		break;
	case C_ERR:
		buf_add(o, err_name[c->err], -1);
		break;
	case C_STR:
		/* one that would be taken for something else */
		if (fmts[xfs[c->style].fmt].kind != K_TEXT &&
		    (c->s->s[0] == '=' || c->s->s[0] == '\'' || read_input(c->s->s, &v, &k) != C_STR))
			buf_add(o, "'", 1);
		buf_add(o, c->s->s, c->s->n);
		break;
	case C_FORM:
		if (c->f->code->flags & CF_ARRAY)
			buf_add(o, "{", 1);
		buf_add(o, "=", 1);
		code_write(c->f->code, P_USER, s->id, row, col, o);
		if (c->f->code->flags & CF_ARRAY)
			buf_add(o, "}", 1);
	}
}
