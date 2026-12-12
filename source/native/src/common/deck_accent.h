#ifndef ID6_DECK_ACCENT_H
#define ID6_DECK_ACCENT_H

#include <stdio.h>
#include <string.h>

#define ID6_ACCENT_DIR "/var/opt/hmi/data/ID5/DeckAppearance-accent"
#define ID6_FACTORY_ACCENT_FILE ID6_ACCENT_DIR "/colour"
#define ID6_APP_ACCENT_FILE ID6_ACCENT_DIR "/app-colour"

enum { id6_default_accent = 0x84d5d0, id6_accent_image_first = 65200,
       id6_accent_model = 65300 };

static const char* const id6_accent_presets[] = {
    "4AB8E0", "A68CFF", "43C693", "E46855",
    "E2EBFA", "4C73ED", "344DB8", "27C9C3",
    "8ADBB6", "A4D745", "E8D44E", "F0AB3F",
    "F67939", "F183A5", "D248A2", "C3A8ED",
    "F04444", "C7184D", "8B263A", "C29B84",
};

static inline unsigned id6_hex_accent(const char* text)
{
    if (strlen(text) != 6) return id6_default_accent;
    unsigned rgb = 0;
    for (unsigned i = 0; i < 6; ++i) {
        const unsigned char c = (unsigned char)text[i];
        unsigned digit;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10u;
        else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10u;
        else return id6_default_accent;
        rgb = (rgb << 4) | digit;
    }
    return rgb;
}

static inline unsigned id6_read_accent(const char *path)
{
    FILE *file = fopen(path, "r");
    if (!file) return id6_default_accent;
    char text[12];
    const int complete = fgets(text, sizeof text, file) && fgetc(file) == EOF && !ferror(file);
    fclose(file);
    if (!complete) return id6_default_accent;
    const size_t len = strcspn(text, "\r\n");
    if (strlen(text + len) != strspn(text + len, "\r\n")) return id6_default_accent;
    text[len] = 0;
    return id6_hex_accent(text);
}

static inline unsigned id6_native_accent_image(void)
{
    const unsigned rgb = id6_read_accent(ID6_APP_ACCENT_FILE);
    for (unsigned i = 0; i < sizeof id6_accent_presets / sizeof *id6_accent_presets; ++i)
        if (id6_hex_accent(id6_accent_presets[i]) == rgb) return id6_accent_image_first + i + 1u;
    return id6_accent_image_first;
}

#endif
