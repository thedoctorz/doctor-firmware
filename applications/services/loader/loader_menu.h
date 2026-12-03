#pragma once
#include <furi.h>
#include <gui/modules/menu.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LoaderMenu LoaderMenu;

typedef enum {
    LoaderMenuStartViewPrimary,
    LoaderMenuStartViewSettings,
} LoaderMenuStartView;

typedef struct {
    char* name;
    LoaderMenuStartView start_view;
    const char* settings_selection;
} LoaderMenuLaunch;

LoaderMenu* loader_menu_alloc(
    void (*closed_cb)(void*),
    void* context,
    LoaderMenuStartView start_view,
    const MenuStyle* style,
    const LoaderMenuLaunch* restore);

LoaderMenuLaunch loader_menu_free(LoaderMenu* loader_menu);

void loader_menu_set_style(LoaderMenu* loader_menu, const MenuStyle* style);

#ifdef __cplusplus
}
#endif
