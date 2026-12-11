#include <stdlib.h>
#include <string.h>
#include "session.h"

/*
 * Ownership rules:
 * - A session owns its own copy of id and its own copy of data.
 * - session_destroy() frees everything the session owns, exactly once.
 */

static char *dup_string(const char *src)
{
	size_t len;
	char *copy;

	len = strlen(src);
	copy = (char *)malloc(len + 1);
	if (!copy)
		return NULL;
	memcpy(copy, src, len + 1);
	return copy;
}

session_t *session_create(const char *id, unsigned int uid, const unsigned char *data, size_t data_len)
{
	session_t *s;

	if (!id || (data_len > 0 && !data))
		return NULL;

	s = (session_t *)malloc(sizeof(*s));
	if (!s)
		return NULL;

	s->id = dup_string(id);
	if (!s->id) {
		free(s);
		return NULL;
	}

	s->uid = uid;
	s->data = NULL;
	s->data_len = 0;

	if (data_len > 0) {
		s->data = (unsigned char *)malloc(data_len);
		if (!s->data) {
			free(s->id);
			free(s);
			return NULL;
		}
		memcpy(s->data, data, data_len);
		s->data_len = data_len;
	}

	return s;
}

int session_set_data(session_t *s, const unsigned char *data, size_t data_len)
{
	unsigned char *tmp;

	if (!s)
		return 0;

	if (data_len == 0) {
		free(s->data);
		s->data = NULL;
		s->data_len = 0;
		return 1;
	}

	if (!data)
		return 0;

	tmp = (unsigned char *)malloc(data_len);
	if (!tmp)
		return 0;

	memcpy(tmp, data, data_len);
	free(s->data);
	s->data = tmp;
	s->data_len = data_len;
	return 1;
}

void session_destroy(session_t *s)
{
	if (!s)
		return;

	free(s->id);
	s->id = NULL;
	free(s->data);
	s->data = NULL;
	s->data_len = 0;
	free(s);
}
