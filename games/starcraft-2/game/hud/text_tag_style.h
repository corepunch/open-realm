#ifndef SC2_TEXT_TAG_STYLE_H
#define SC2_TEXT_TAG_STYLE_H

/* Sparse, game-private authored style state. Wire serialization resolves the
 * paths to image configstrings and never copies this in-memory struct. */
typedef struct {
    uint8_t flags, align_h, align_v, text_align_h, text_align_v;
    float max_width, max_height, background_border_x, background_border_y;
    float background_offset_x, background_offset_y, gravity;
    float background_transparency, edge_transparency;
    uint32_t background_color, edge_color;
    char background_image[128], edge_image[4][128];
    int32_t edge_x[4], edge_y[4];
} sc2TextTagStyleData_t;

#endif
