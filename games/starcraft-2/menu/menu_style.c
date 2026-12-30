#include "menu_local.h"
#include "menu_style.h"
#include "common/tinyxml.h"
#include <ctype.h>

#define SC2_STYLE_PATH "UI/FontStyles.SC2Style"
#define SC2_STYLE_MAX_DEPTH 32

static xmlDoc *styles_doc;
static xmlNode *styles_root;

static cstring_t SC2_StyleAttr(xmlNode *node, cstring_t name) {
    return node ? (cstring_t)xmlGetProp(node, (xmlChar const *)name) : NULL;
}

static xmlNode *SC2_FindStyle(cstring_t name) {
    if (!name || !styles_root) return NULL;
    for (xmlNode *node = styles_root->children; node; node = node->next) {
        if (node->type == XML_ELEMENT_NODE && !strcasecmp((cstring_t)node->name, "Style")) {
            cstring_t candidate = SC2_StyleAttr(node, "name");
            if (candidate && !strcasecmp(candidate, name)) return node;
        }
    }
    return NULL;
}

static cstring_t SC2_FindConstant(cstring_t name) {
    if (!name || !styles_root) return NULL;
    for (xmlNode *node = styles_root->children; node; node = node->next) {
        if (node->type == XML_ELEMENT_NODE && !strcasecmp((cstring_t)node->name, "Constant")) {
            cstring_t candidate = SC2_StyleAttr(node, "name");
            if (candidate && !strcasecmp(candidate, name)) return SC2_StyleAttr(node, "val");
        }
    }
    return NULL;
}

static xmlNode *SC2_FindFontGroup(cstring_t name) {
    if (!name || !styles_root) return NULL;
    for (xmlNode *node = styles_root->children; node; node = node->next) {
        if (node->type == XML_ELEMENT_NODE && !strcasecmp((cstring_t)node->name, "FontGroup")) {
            cstring_t candidate = SC2_StyleAttr(node, "name");
            if (candidate && !strcasecmp(candidate, name)) return node;
        }
    }
    return NULL;
}

static cstring_t SC2_ResolveValue(cstring_t value, char *out, size_t out_size, unsigned depth) {
    if (!value || !out || !out_size) return NULL;
    if (value[0] == '#' && depth < SC2_STYLE_MAX_DEPTH) {
        cstring_t constant = SC2_FindConstant(value + 1);
        if (constant) return SC2_ResolveValue(constant, out, out_size, depth + 1);
        /* A leading hash also appears on literal hex colors. */
        if (strlen(value + 1) == 6 || strlen(value + 1) == 8) value++;
    }
    snprintf(out, out_size, "%s", value);
    return out;
}

static bool SC2_ResolveFontValue(cstring_t value, char *out, size_t out_size, unsigned depth) {
    if (!value || !out || !out_size || depth >= SC2_STYLE_MAX_DEPTH) return false;
    cstring_t name = value[0] == '#' ? value + 1 : value;
    cstring_t constant = SC2_FindConstant(name);
    if (constant) return SC2_ResolveFontValue(constant, out, out_size, depth + 1);
    xmlNode *group = SC2_FindFontGroup(name);
    if (group) {
        bool found = false;
        for (xmlNode *range = group->children; range; range = range->next) {
            if (range->type != XML_ELEMENT_NODE || strcasecmp((cstring_t)range->name, "CodepointRange")) continue;
            cstring_t font = SC2_StyleAttr(range, "font");
            if (font) found = SC2_ResolveFontValue(font, out, out_size, depth + 1);
        }
        return found;
    }
    if (value[0] == '#' && !constant) return false;
    size_t i = 0;
    while (value[i] && i + 1 < out_size) {
        out[i] = value[i] == '\\' ? '/' : value[i];
        i++;
    }
    out[i] = '\0';
    return value[i] == '\0';
}

static int SC2_StyleJustify(cstring_t value, bool vertical, int fallback) {
    if (!value) return fallback;
    if (!strcasecmp(value, "Center") || !strcasecmp(value, "Middle")) return 1;
    if ((!vertical && !strcasecmp(value, "Right")) || (vertical && !strcasecmp(value, "Bottom"))) return 2;
    if ((!vertical && !strcasecmp(value, "Left")) || (vertical && !strcasecmp(value, "Top"))) return 0;
    return fallback;
}

static bool SC2_ParseStyleColor(cstring_t value, color32_t *out) {
    if (!value || !out) return false;
    int r, g, b, a = 255;
    if (strchr(value, ',')) {
        int count = sscanf(value, " %d , %d , %d , %d", &r, &g, &b, &a);
        if (count < 3) return false;
        if (count == 3) a = 255;
    } else {
        while (*value == '#') value++;
        size_t length = strlen(value);
        if (length != 6 && length != 8) return false;
        unsigned parsed = 0;
        for (size_t i = 0; i < length; i++) {
            unsigned char ch = (unsigned char)value[i];
            unsigned digit = ch >= '0' && ch <= '9' ? ch - '0' :
                             ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 :
                             ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : 16;
            if (digit > 15) return false;
            parsed = (parsed << 4) | digit;
        }
        if (length == 8) {
            a = (int)(parsed >> 24);
            r = (int)((parsed >> 16) & 255);
            g = (int)((parsed >> 8) & 255);
            b = (int)(parsed & 255);
        } else {
            r = (int)(parsed >> 16);
            g = (int)((parsed >> 8) & 255);
            b = (int)(parsed & 255);
        }
    }
    *out = (color32_t){ (uint8_t)MIN(MAX(r, 0), 255), (uint8_t)MIN(MAX(g, 0), 255),
                        (uint8_t)MIN(MAX(b, 0), 255), (uint8_t)MIN(MAX(a, 0), 255) };
    return true;
}

static void SC2_ApplyStyleValue(xmlNode *node, cstring_t attr, char *resolved, size_t size) {
    cstring_t value = SC2_StyleAttr(node, attr);
    if (value) SC2_ResolveValue(value, resolved, size, 0);
}

static bool SC2_StyleFlag(cstring_t flags, cstring_t wanted, bool fallback) {
    if (!flags) return fallback;
    while (*flags) {
        while (*flags == '|' || isspace((unsigned char)*flags)) flags++;
        cstring_t start = flags;
        while (*flags && *flags != '|') flags++;
        cstring_t end = flags;
        while (end > start && isspace((unsigned char)end[-1])) end--;
        bool disabled = start < end && *start == '!';
        if (disabled) start++;
        if ((size_t)(end - start) == strlen(wanted) && !strncasecmp(start, wanted, (size_t)(end - start)))
            fallback = !disabled;
    }
    return fallback;
}

static bool SC2_ResolveStyle(xmlNode *node, sc2MenuStyle_t *style, xmlNode **stack, unsigned depth) {
    if (!node || depth >= SC2_STYLE_MAX_DEPTH) return false;
    for (unsigned i = 0; i < depth; i++) if (stack[i] == node) return false;
    stack[depth] = node;

    cstring_t parent_name = SC2_StyleAttr(node, "template");
    if (parent_name) {
        xmlNode *parent = SC2_FindStyle(parent_name);
        if (parent) {
            if (!SC2_ResolveStyle(parent, style, stack, depth + 1)) return false;
        } else {
            /* Some dialog styles name a font constant directly in their template slot. */
            if (!SC2_ResolveFontValue(parent_name, style->font, sizeof(style->font), 0)) return false;
        }
    }

    char value[256];
    cstring_t font = SC2_StyleAttr(node, "font");
    if (font && !SC2_ResolveFontValue(font, style->font, sizeof(style->font), 0)) return false;
    SC2_ApplyStyleValue(node, "height", value, sizeof(value));
    if (SC2_StyleAttr(node, "height")) {
        char *end = NULL;
        long height = strtol(value, &end, 10);
        if (end != value && !*end) style->height = (int)MIN(MAX(height, 0), 65535);
    }
    SC2_ApplyStyleValue(node, "textcolor", value, sizeof(value));
    if (SC2_StyleAttr(node, "textcolor")) SC2_ParseStyleColor(value, &style->color);
    SC2_ApplyStyleValue(node, "highlightcolor", value, sizeof(value));
    if (SC2_StyleAttr(node, "highlightcolor")) SC2_ParseStyleColor(value, &style->highlight);
    SC2_ApplyStyleValue(node, "disabledcolor", value, sizeof(value));
    if (SC2_StyleAttr(node, "disabledcolor")) SC2_ParseStyleColor(value, &style->disabled);
    style->glow = SC2_StyleFlag(SC2_StyleAttr(node, "styleflags"), "Glow", style->glow);
    SC2_ApplyStyleValue(node, "glowcolor", value, sizeof(value));
    if (SC2_StyleAttr(node, "glowcolor")) SC2_ParseStyleColor(value, &style->glow_color);
    style->hjustify = SC2_StyleJustify(SC2_StyleAttr(node, "hjustify"), false, style->hjustify);
    style->vjustify = SC2_StyleJustify(SC2_StyleAttr(node, "vjustify"), true, style->vjustify);
    return true;
}

bool SC2_ReadStyles(void) {
    void *data = NULL;
    int size;
    xmlDoc *doc;
    if (!mi.FS_ReadFile || !mi.FS_FreeFile) return false;
    size = mi.FS_ReadFile(SC2_STYLE_PATH, &data);
    if (size <= 0 || !data) {
        if (data) mi.FS_FreeFile(data);
        return false;
    }
    doc = xmlReadMemory((char const *)data, size, SC2_STYLE_PATH, NULL,
                        XML_PARSE_RECOVER | XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING);
    mi.FS_FreeFile(data);
    if (!doc || !xmlDocGetRootElement(doc)) {
        xmlFreeDoc(doc);
        return false;
    }
    SC2_FreeStyles();
    styles_doc = doc;
    styles_root = xmlDocGetRootElement(doc);
    return true;
}

bool SC2_GetStyle(cstring_t name, sc2MenuStyle_t *out) {
    if (!out) return false;
    xmlNode *node = SC2_FindStyle(name), *stack[SC2_STYLE_MAX_DEPTH];
    if (!node) return false;
    *out = (sc2MenuStyle_t){
        .color = { 255, 255, 255, 255 },
        .highlight = { 255, 255, 255, 255 },
        .disabled = { 128, 128, 128, 255 },
        .glow_color = { 0, 0, 0, 0 },
    };
    return SC2_ResolveStyle(node, out, stack, 0);
}

void SC2_FreeStyles(void) {
    xmlFreeDoc(styles_doc);
    styles_doc = NULL;
    styles_root = NULL;
}
