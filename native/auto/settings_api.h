/* SPDX-License-Identifier: GPL-3.0-or-later
 * Included after the HTTP transport. Catalog strings are build-time constants.
 * All mutable strings (log lines) go through revo_web_json_esc. */
static inline void rv_web_catalog(struct revo_web *w, struct revo_web_client *cl,
                                  size_t pos, int64_t now) {
    const struct rv_values *s = &w->settings.values;
    const int lang = rv_english(s->v[RS_LANGUAGE], w->game_language);
    int n;
#define RV_APPEND(...) do { \
    if (pos >= sizeof(cl->body)) goto overflow; \
    n = snprintf(cl->body + pos, sizeof(cl->body) - pos, __VA_ARGS__); \
    if (n < 0 || (size_t)n >= sizeof(cl->body) - pos) goto overflow; \
    pos += (size_t)n; \
} while (0)
    RV_APPEND("\"revision\":%u,\"error\":%d,\"en\":%d,\"sections\":[\"%s\",\"%s\",\"%s\"],\"rows\":[",
              w->settings.revision, w->save_error, lang, rv_sections[0][lang],
              rv_sections[1][lang], rv_sections[2][lang]);
    for (int i = 0; i < REVO_STAB_NROWS; ++i) {
        const struct rv_definition *d = &rv_defs[i];
        if (i == RS_PREFER_HZ && !w->conflict) continue;
        RV_APPEND("%s{\"key\":\"%s\",\"section\":%d,\"label\":\"%s\",\"help\":\"%s\",\"apply\":%d,\"value\":%d,\"options\":[",
                  i ? "," : "", d->key, rv_section(i), d->label[lang], d->help[lang], d->apply,
                  i == RS_RESET ? 0 : s->v[i]);
        for (int j = 0; j < d->count; ++j)
            RV_APPEND("%s\"%s\"", j ? "," : "", d->values[lang][j]);
        RV_APPEND("]}");
    }
    RV_APPEND("]}\n");
#undef RV_APPEND
    revo_web_prep_reply(cl, 200, "OK", "application/json; charset=utf-8", cl->body, pos, now);
    return;
overflow:
    revo_web_prep_reply(cl, 500, "Internal Server Error", "text/plain", "response too large", 18, now);
}

static inline int rv_web_write(struct revo_web *w, const char *query) {
    char name[32], value[12];
    if (!revo_web_query_get(query, "id", name, sizeof(name)) ||
        !revo_web_query_get(query, "v", value, sizeof(value))) return 400;
    const int i = rv_key(name);
    if (i < 0 || (i == RS_PREFER_HZ && (!w->conflict || w->settings.values.v[RS_REVOHZ]))) return 400;
    struct rv_values next = w->settings.values;
    uint32_t fields;
    if (i == RS_RESET) {
        if (strcmp(value, "confirm")) return 400;
        next = rv_defaults();
        fields = RV_FIELDS;
    } else {
        if (value[0] < '0' || value[0] > '7' || value[1] || value[0] - '0' >= rv_defs[i].count)
            return 400;
        next.v[i] = (uint8_t)(value[0] - '0');
        fields = 1u << i;
    }
    w->save_error = !rv_commit(w->base_dir, &w->settings, next, fields, w->settings.ack);
    return w->save_error ? 503 : 200;
}
