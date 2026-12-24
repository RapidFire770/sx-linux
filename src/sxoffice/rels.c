/*
 * rels.c - which parts of a .docx, .xlsx or .pptx file belong together.
 *
 * Such a file is a zip with many files. One names another by a number, and
 * a list beside it (_rels/NAME.rels) says which file the number is.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "office.h"

/* "../media/a.png", named by "xl/drawings/b.xml", is "xl/media/a.png" */
static char *whole(const char *part, const char *to)
{
	const char *s = strrchr(part, '/');
	int n = s ? s + 1 - part : 0;
	char *o = xalloc(n + strlen(to) + 1);

	if (*to == '/')
		return strcpy(o, to + 1);
	while (!strncmp(to, "../", 3) || !strncmp(to, "./", 2)) {
		if (to[1] == '.') {
			for (n = n ? n - 1 : 0; n > 0 && part[n - 1] != '/'; n--)
				;
			to++;
		}
		to += 2;
	}
	memcpy(o, part, n);
	strcpy(o + n, to);
	return o;
}

struct rel *rels_read(struct zip *z, const char *part)
{
	char name[200];
	const char *s = strrchr(part, '/');
	struct rel *list = NULL;
	struct xml *x;
	int k, n = s ? s + 1 - part : 0;

	snprintf(name, sizeof(name), "%.*s_rels/%s.rels", n, part, part + n);
	x = xml_open(z, name);
	while (x && (k = xml_next(x)) != XML_END) {
		const char *id, *to, *type;
		struct rel *r;

		if (k != XML_OPEN || !IS(x, "Relationship"))
			continue;
		id = xml_att(x, "Id");
		to = xml_att(x, "Target");
		type = xml_att(x, "Type");
		if (!id || !to)
			continue;
		r = xalloc(sizeof(*r));
		r->id = xstrdup(id);
		type = type ? strrchr(type, '/') : NULL;
		r->type = xstrdup(type ? type + 1 : "");
		s = xml_att(x, "TargetMode");
		r->outside = s && !strcmp(s, "External");
		r->to = r->outside ? xstrdup(to) : whole(part, to);
		r->next = list;
		list = r;
	}
	xml_close(x);
	return list;
}

struct rel *rel_find(struct rel *r, const char *id)
{
	for (; r && (!id || strcmp(id, r->id)); r = r->next)
		;
	return r;
}

/* the one of a type, such as "styles" */
struct rel *rel_type(struct rel *r, const char *type)
{
	for (; r && (r->outside || strcmp(type, r->type)); r = r->next)
		;
	return r;
}

void rels_free(struct rel *r)
{
	struct rel *n;

	for (; r; r = n) {
		n = r->next;
		free(r->id);
		free(r->to);
		free(r->type);
		free(r);
	}
}
