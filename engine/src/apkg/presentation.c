/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper */
#include "apkg_client.h"
#include "internal.h"
#include <string.h>

static const char *const fields[] = {"summary", "category", "license", "repository", "maturity"};
#define FIELDS (sizeof fields / sizeof *fields)
static const size_t bounds[] = {4096, 255, 4096, 4096, 15};
static const char *const words[] = {"stable", "testing", "experimental"};

int ak_presentation_valid(const ak_json *json, int object) {
    if (object < 0)
        return 1;
    if (!ak_fields_optional(json, object, NULL, 0, fields, FIELDS))
        return 0;
    char text[4097];
    for (size_t i = 0; i < FIELDS; i++) {
        int token = ak_member(json, object, fields[i]);
        if (token < 0)
            continue;
        if (ak_string(json, token, text, bounds[i] + 1))
            return 0;
        for (const unsigned char *p = (const unsigned char *)text; *p; p++)
            if (*p < 32 || *p == 127)
                return 0;
        if (i == FIELDS - 1 && strcmp(text, words[0]) && strcmp(text, words[1]) && strcmp(text, words[2]))
            return 0;
    }
    return 1;
}
/* How far a signed build is, by its author. One that does not say is Stable:
 * every manifest written before there was the field is. */
int ak_maturity(apkg_bytes presentation) {
    char *text = NULL;
    int level = 0;
    if (!apkg_presentation_field(presentation, "maturity", &text, NULL) && text)
        for (int i = 0; i < 3; i++)
            if (!strcmp(text, words[i]))
                level = i;
    apkg_client_text_free(text);
    return level;
}
const char *apkg_maturity_word(int level) { return words[level < 0 || level > 2 ? 0 : level]; }
/* What the user agreed to for this program: the operation's own word, or
 * that of the installed build. */
static int asked;
void apkg_client_maturity(int most) { asked = most < 0 || most > 2 ? 0 : most; }
int ak_maturity_asked(void) { return asked; }
/* The same for what a catalogue offers: apart from it, because a window reads
 * its catalogue while its worker installs. */
static int shown;
void ak_maturity_show(int most) { shown = most < 0 || most > 2 ? 0 : most; }
int ak_maturity_shown(void) { return shown; }
int ak_maturity_have(const apkg_snapshot *s, apkg_text name) {
    for (uint64_t i = 0;; i++) {
        const apkg_installed_view *v;
        if (apkg_snapshot_installed_at(s, i, &v, NULL))
            return 0;
        if (v->name.value.size == name.size && !memcmp(v->name.value.data, name.data, name.size)) {
            apkg_inspection *in = NULL;
            int level = apkg_snapshot_inspect(s, i, &in, NULL) ? 0 : ak_maturity(apkg_inspection_get(in)->presentation);
            apkg_inspection_free(in);
            return level;
        }
    }
}

apkg_status apkg_presentation_field(apkg_bytes record, const char *field,
                                    char **out, apkg_error **error) {
    if (error)
        *error = NULL;
    if (!out)
        return APKG_INVALID;
    *out = NULL;
    if (!field)
        return APKG_INVALID;
    size_t selected = 0;
    while (selected < FIELDS && strcmp(field, fields[selected]))
        selected++;
    if (selected == FIELDS)
        return APKG_INVALID;
    if (!record.size)
        return APKG_NOT_FOUND;
    if (!record.data)
        return APKG_INVALID;
    if (record.size > 32768)
        return APKG_LIMIT;
    ak_json json = {0};
    int parsed = ak_json_parse(record.data, record.size, &json);
    if (parsed)
        return parsed == -2 ? APKG_NOMEM : APKG_INVALID;
    apkg_status code = APKG_INVALID;
    if (!ak_presentation_valid(&json, 0))
        goto done;
    int token = ak_member(&json, 0, field);
    if (token < 0) {
        code = APKG_NOT_FOUND;
        goto done;
    }
    char text[4097];
    if (ak_string(&json, token, text, bounds[selected] + 1))
        goto done;
    *out = ak_copy(text, strlen(text));
    code = *out ? APKG_OK : APKG_NOMEM;
done:
    ak_json_free(&json);
    return code;
}
