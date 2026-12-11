#include <stdlib.h>
#include <string.h>
#include "store.h"

/*
 * Ownership rules:
 * - store_add() always takes ownership of the session it receives:
 *   on success the store keeps it, on failure the store destroys it,
 *   so the caller must never use or free it after the call.
 * - store_delete() with out == NULL destroys the session.
 *   With out != NULL, ownership is transferred to the caller through *out,
 *   and the store does NOT destroy it.
 * - store_destroy() frees every node and every session still in the store.
 */

void store_init(store_t *st)
{
	if (st)
		st->head = NULL;
}

static node_t *node_create(session_t *s)
{
	node_t *n = (node_t *)malloc(sizeof(*n));
	if (!n)
		return NULL;
	n->sess = s;
	n->next = NULL;
	return n;
}

int store_add(store_t *st, session_t *s)
{
	node_t *n, *cur;

	if (!st || !s || !s->id) {
		session_destroy(s);
		return 0;
	}

	cur = st->head;
	while (cur) {
		if (cur->sess && cur->sess->id && strcmp(cur->sess->id, s->id) == 0) {
			session_destroy(s);
			return 0;
		}
		cur = cur->next;
	}

	n = node_create(s);
	if (!n) {
		session_destroy(s);
		return 0;
	}

	n->next = st->head;
	st->head = n;
	return 1;
}

session_t *store_get(store_t *st, const char *id)
{
	node_t *cur;

	if (!st || !id)
		return NULL;

	cur = st->head;
	while (cur) {
		if (cur->sess && cur->sess->id && strcmp(cur->sess->id, id) == 0)
			return cur->sess;
		cur = cur->next;
	}
	return NULL;
}

int store_delete(store_t *st, const char *id, session_t **out)
{
	node_t *cur, *prev;

	if (out)
		*out = NULL;

	if (!st || !id)
		return 0;

	prev = NULL;
	cur = st->head;

	while (cur) {
		if (cur->sess && cur->sess->id && strcmp(cur->sess->id, id) == 0) {
			if (prev)
				prev->next = cur->next;
			else
				st->head = cur->next;

			if (out)
				*out = cur->sess;
			else
				session_destroy(cur->sess);

			cur->sess = NULL;
			cur->next = NULL;
			free(cur);
			return 1;
		}
		prev = cur;
		cur = cur->next;
	}

	return 0;
}

void store_destroy(store_t *st)
{
	node_t *cur, *next;

	if (!st)
		return;

	cur = st->head;
	while (cur) {
		next = cur->next;
		session_destroy(cur->sess);
		cur->sess = NULL;
		free(cur);
		cur = next;
	}
	st->head = NULL;
}
