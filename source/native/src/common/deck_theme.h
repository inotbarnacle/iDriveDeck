#ifndef ID6_DECK_THEME_H
#define ID6_DECK_THEME_H

#include <stdio.h>

#define ID6_THEME_FILE "/var/opt/hmi/data/ID5/idrivedeck-theme.bin"

enum deck_theme { theme_default, theme_carplay, theme_frutiger, theme_hud, theme_count };
enum { theme_wallpaper_count = 18 };
struct deck_theme_settings { unsigned theme, wallpaper; };
static const char *const id6_theme_names[] = {"默认", "CarPlay 风格", "Frutiger", "HUD 极简"};
static const char *const id6_wallpaper_names[] = {
    "蓝色-深", "蓝色-浅", "棕色-深", "棕色-浅", "深蓝-深", "深蓝-浅",
    "绿色-深", "绿色-浅", "灰色-深", "灰色-浅", "主视觉-深", "主视觉-浅",
    "紫色-深", "紫色-浅", "红色-深", "红色-浅", "青色-深", "青色-浅"
};

static inline struct deck_theme_settings id6_read_theme(const char *path)
{
    struct deck_theme_settings settings = {theme_default, 0};
    FILE *file = fopen(path, "rb");
    if (!file) return settings;
    unsigned char data[4];
    const int valid = fread(data, 1, sizeof data, file) == sizeof data &&
                      fgetc(file) == EOF && !ferror(file) && data[0] == 'T' && data[1] == 1 &&
                      data[2] < theme_count && data[3] < theme_wallpaper_count;
    fclose(file);
    if (valid) {
        settings.theme = data[2];
        settings.wallpaper = data[3];
    }
    return settings;
}
#endif
