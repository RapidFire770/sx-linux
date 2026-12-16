/*
 * sxcat.h - program categories, shared by the desktop and the Store.
 *
 * Each program belongs to one category. The Start menu shows one entry
 * per category that has programs in it (Accessories, Games, ...), and the
 * Store groups its list the same way. A Store package picks its category
 * with a "category=" line in app.txt (one of cat_key below); anything
 * else, or none, puts it under Other.
 */
#ifndef SXCAT_H
#define SXCAT_H

enum {
	CAT_ACCESSORIES, CAT_DEVELOPMENT, CAT_GAMES, CAT_GRAPHICS,
	CAT_INTERNET, CAT_OFFICE, CAT_SOUND, CAT_SYSTEM, CAT_OTHER, NCAT
};

static const char *const cat_key[NCAT] = {
	"accessories", "development", "games", "graphics",
	"internet", "office", "sound", "system", "other"
};

static const char *const cat_label[NCAT] = {
	"Accessories", "Development", "Games", "Graphics",
	"Internet", "Office", "Sound", "System", "Other"
};

/* the category for a "category=" value; upper or lower case */
static int cat_find(const char *s)
{
	int c, i;

	for (c = 0; c < NCAT; c++) {
		for (i = 0; s[i] && cat_key[c][i]; i++)
			if ((s[i] | 0x20) != cat_key[c][i])
				break;
		if (!s[i] && !cat_key[c][i])
			return c;
	}
	return CAT_OTHER;
}

#endif
