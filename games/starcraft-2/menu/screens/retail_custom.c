#include "../menu_screen.h"
#include "../menu_maps.h"
#include "../menu_map_info.h"
#include "../retail_custom.h"
#include "client/keys.h"

enum { SC2_RETAIL_CUSTOM_ITEMS = 12 };

typedef struct {
    sc2BaseFrame_t *frame, *name;
    cstring_t path;
} sc2RetailCustomItem_t;

static struct {
    bool active;
    sc2BaseFrame_t *root, *list, *empty, *create, *load;
    sc2RetailCustomItem_t items[SC2_RETAIL_CUSTOM_ITEMS];
    char names[SC2_RETAIL_CUSTOM_ITEMS][128];
    sc2MenuMaps_t maps;
    unsigned first, selected;
} retail_custom;

static void SC2_RetailCustomRefresh(void);
static void SC2_RetailCustomItemEvent(sc2BaseFrame_t *frame, float x, float y, int button, bool down);

static void SC2_RetailCustomClear(void) {
    if (!retail_custom.active) return;
    if (SC2_MenuFocused() == retail_custom.create || SC2_MenuFocused() == retail_custom.load) SC2_MenuFocus(NULL);
    FOR_LOOP(i, SC2_RETAIL_CUSTOM_ITEMS) {
        if (SC2_MenuFocused() == retail_custom.items[i].frame) SC2_MenuFocus(NULL);
        if (retail_custom.items[i].frame) {
            retail_custom.items[i].frame->on_event = NULL;
            retail_custom.items[i].frame->ui_flags &= ~SC2_UIFLAG_CHECKED;
        }
    }
    if (retail_custom.create) retail_custom.create->on_event = NULL;
    if (retail_custom.load) retail_custom.load->on_event = NULL;
    SC2_MenuFreeMaps(&retail_custom.maps, &mi);
    memset(&retail_custom, 0, sizeof(retail_custom));
}

void SC2_RetailCustomShutdown(void) { SC2_RetailCustomClear(); }

static bool SC2_RetailCustomBind(void) {
    retail_custom.root = SC2_LayoutFindFrameByName("OfflineMelee");
    if (!retail_custom.root) return false;
    retail_custom.list = SC2_LayoutFindChildFrame(retail_custom.root, "GamesTileList");
    retail_custom.empty = SC2_LayoutFindChildFrame(retail_custom.root, "ListEmpty");
    retail_custom.create = SC2_LayoutFindChildFrame(retail_custom.root, "CreateButton");
    retail_custom.load = SC2_LayoutFindChildFrame(retail_custom.root, "LoadButton");
    if (!retail_custom.list || !retail_custom.empty || !retail_custom.create) return false;
    FOR_LOOP(i, SC2_RETAIL_CUSTOM_ITEMS) {
        char name[16];
        snprintf(name, sizeof(name), "Item%u", i);
        retail_custom.items[i].frame = SC2_LayoutFindChildFrame(retail_custom.list, name);
        retail_custom.items[i].name = SC2_LayoutFindChildFrame(retail_custom.items[i].frame, "Name");
    }
    return true;
}

static void SC2_RetailCustomSetName(unsigned slot, cstring_t path) {
    sc2MenuMapInfo_t info;
    cstring_t file, dot;
    size_t length;
    retail_custom.names[slot][0] = 0;
    if (!path) return;
    SC2_MenuReadMapInfo(&info, &mi, path);
    if (*info.title) {
        snprintf(retail_custom.names[slot], sizeof(retail_custom.names[slot]), "%s", info.title);
        return;
    }
    file = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
    dot = strrchr(file, '.');
    length = dot ? (size_t)(dot - file) : strlen(file);
    length = MIN(length, sizeof(retail_custom.names[slot]) - 1);
    memcpy(retail_custom.names[slot], file, length);
    retail_custom.names[slot][length] = 0;
}

static void SC2_RetailCustomRefresh(void) {
    unsigned count = ARRAY_COUNT(retail_custom.maps.paths);
    SC2_SetFrameHidden(retail_custom.empty, count != 0);
    SC2_SetFrameHidden(retail_custom.list, count == 0);
    SC2_SetFrameHidden(retail_custom.create, count == 0);
    retail_custom.create->ui_flags &= ~SC2_UIFLAG_DISABLED;
    if (!count) retail_custom.create->ui_flags |= SC2_UIFLAG_DISABLED;
    if (retail_custom.load) retail_custom.load->ui_flags |= SC2_UIFLAG_DISABLED;
    FOR_LOOP(i, SC2_RETAIL_CUSTOM_ITEMS) {
        sc2RetailCustomItem_t *item = &retail_custom.items[i];
        cstring_t path = SC2_MenuMapPath(&retail_custom.maps, retail_custom.first + i);
        SC2_SetFrameHidden(item->frame, !path);
        if (!item->frame) continue;
        item->frame->on_event = path ? SC2_RetailCustomItemEvent : NULL;
        if (path) {
            if (item->path != path) {
                SC2_RetailCustomSetName(i, path);
                item->path = path;
                if (item->name) SC2_SetFrameText(item->name, retail_custom.names[i]);
            }
            if (retail_custom.first + i == retail_custom.selected) item->frame->ui_flags |= SC2_UIFLAG_CHECKED;
            else item->frame->ui_flags &= ~SC2_UIFLAG_CHECKED;
        } else {
            if (item->path && item->name) SC2_SetFrameText(item->name, "");
            item->path = NULL;
            item->frame->ui_flags &= ~SC2_UIFLAG_CHECKED;
        }
    }
}

static void SC2_RetailCustomItemEvent(sc2BaseFrame_t *frame, float x, float y, int button, bool down) {
    if (down || !retail_custom.active) return;
    FOR_LOOP(i, SC2_RETAIL_CUSTOM_ITEMS)
        if (retail_custom.items[i].frame == frame && SC2_MenuMapPath(&retail_custom.maps, retail_custom.first + i)) {
            retail_custom.selected = retail_custom.first + i;
            SC2_RetailCustomRefresh();
            return;
        }
}

static void SC2_RetailCustomLaunch(sc2BaseFrame_t *frame, float x, float y, int button, bool down) {
    cstring_t path = SC2_MenuMapPath(&retail_custom.maps, retail_custom.selected);
    char safe_path[MAX_PATHLEN], command[MAX_PATHLEN + 8];
    if (down || !retail_custom.active || !path || strlen(path) >= sizeof(safe_path)) return;
    snprintf(safe_path, sizeof(safe_path), "%s", path);
    if (!SC2_MenuMapValid(safe_path) || snprintf(command, sizeof(command), "map \"%s\"", safe_path) >= (int)sizeof(command)) return;
    SC2_QueueCommand(command);
}

void SC2_RetailCustomShow(bool active) {
    if (!active) {
        SC2_RetailCustomClear();
        return;
    }
    if (retail_custom.active) return;
    memset(&retail_custom, 0, sizeof(retail_custom));
    if (!SC2_RetailCustomBind()) {
        memset(&retail_custom, 0, sizeof(retail_custom));
        return;
    }
    retail_custom.active = true;
    if (!SC2_MenuListMaps(&retail_custom.maps, &mi, false))
        fprintf(stderr, "SC2_Menu: could not read local custom map list\n");
    retail_custom.selected = 0;
    retail_custom.create->onclick = NULL;
    retail_custom.create->on_event = SC2_RetailCustomLaunch;
    if (retail_custom.load) {
        retail_custom.load->onclick = NULL;
        retail_custom.load->on_event = NULL;
    }
    FOR_LOOP(i, SC2_RETAIL_CUSTOM_ITEMS)
        if (retail_custom.items[i].frame) {
            retail_custom.items[i].frame->onclick = NULL;
            retail_custom.items[i].frame->on_event = SC2_RetailCustomItemEvent;
        }
    SC2_RetailCustomRefresh();
}

bool SC2_RetailCustomScroll(int delta) {
    unsigned count = ARRAY_COUNT(retail_custom.maps.paths);
    unsigned max_first = count > SC2_RETAIL_CUSTOM_ITEMS ? count - SC2_RETAIL_CUSTOM_ITEMS : 0;
    if (!retail_custom.active || !delta || !count) return false;
    if (delta > 0) {
        if (!retail_custom.first) return false;
        retail_custom.first--;
    } else {
        if (retail_custom.first >= max_first) return false;
        retail_custom.first++;
    }
    if (retail_custom.selected < retail_custom.first || retail_custom.selected >= retail_custom.first + SC2_RETAIL_CUSTOM_ITEMS)
        retail_custom.selected = retail_custom.first;
    SC2_RetailCustomRefresh();
    return true;
}

bool SC2_RetailCustomKey(int key) {
    unsigned count = ARRAY_COUNT(retail_custom.maps.paths);
    unsigned max_first = count > SC2_RETAIL_CUSTOM_ITEMS ? count - SC2_RETAIL_CUSTOM_ITEMS : 0;
    if (!retail_custom.active) return false;
    if (key == K_ENTER || key == K_SPACE) {
        SC2_RetailCustomLaunch(NULL, 0, 0, 0, false);
        return true;
    }
    if (!count || (key != K_UPARROW && key != K_DOWNARROW && key != K_PAGEUP && key != K_PAGEDOWN && key != K_HOME && key != K_END))
        return false;
    if (key == K_HOME) retail_custom.selected = 0;
    else if (key == K_END) retail_custom.selected = count - 1;
    else {
        unsigned step = key == K_PAGEUP || key == K_PAGEDOWN ? SC2_RETAIL_CUSTOM_ITEMS : 1;
        if (key == K_UPARROW || key == K_PAGEUP) retail_custom.selected -= MIN(retail_custom.selected, step);
        else retail_custom.selected = MIN(count - 1, retail_custom.selected + step);
    }
    if (retail_custom.selected < retail_custom.first) retail_custom.first = retail_custom.selected;
    if (retail_custom.selected >= retail_custom.first + SC2_RETAIL_CUSTOM_ITEMS)
        retail_custom.first = MIN(max_first, retail_custom.selected - SC2_RETAIL_CUSTOM_ITEMS + 1);
    SC2_RetailCustomRefresh();
    return true;
}
