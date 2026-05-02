/*******************************************************************************
 * Size: 26 px
 * Bpp: 1
 * Opts: --bpp 1 --size 26 --stride 1 --align 1 --font Font Awesome 7 Brands-Regular-400.otf --range 59343 --format lvgl -o pixel_soul_ai_icon_26.c
 ******************************************************************************/

#ifdef __has_include
    #if __has_include("lvgl.h")
        #ifndef LV_LVGL_H_INCLUDE_SIMPLE
            #define LV_LVGL_H_INCLUDE_SIMPLE
        #endif
    #endif
#endif

#ifdef LV_LVGL_H_INCLUDE_SIMPLE
    #include "lvgl.h"
#else
    #include "lvgl/lvgl.h"
#endif



#ifndef PIXEL_SOUL_AI_ICON_26
#define PIXEL_SOUL_AI_ICON_26 1
#endif

#if PIXEL_SOUL_AI_ICON_26

/*-----------------
 *    BITMAPS
 *----------------*/

/*Store the image of the glyphs*/
static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {
    /* U+E7CF "" */
    0x0, 0x30, 0x0, 0x0, 0x1f, 0xc0, 0x0, 0x7,
    0xf, 0xe0, 0x1, 0x83, 0x86, 0x0, 0x71, 0xe0,
    0x20, 0xc, 0x70, 0x6, 0x7, 0x9c, 0x18, 0x41,
    0xf3, 0xf, 0x8c, 0x66, 0x67, 0x1d, 0x9c, 0xcd,
    0xe1, 0xe3, 0x19, 0xee, 0xe, 0x63, 0x30, 0x70,
    0x6c, 0x66, 0xf, 0x8d, 0x8e, 0xc1, 0xb8, 0xd8,
    0xf8, 0x33, 0x1b, 0x87, 0x8e, 0x63, 0x38, 0x3b,
    0xcc, 0x67, 0xc1, 0xd9, 0x98, 0xce, 0x63, 0x37,
    0x18, 0xf8, 0x67, 0xc1, 0x4, 0x1c, 0xe0, 0x30,
    0xf, 0x18, 0x3, 0x7, 0x87, 0x0, 0x3f, 0xc0,
    0xc0, 0x3, 0xfc, 0x70, 0x0, 0x0, 0xf8, 0x0
};


/*---------------------
 *  GLYPH DESCRIPTION
 *--------------------*/

static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {
    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0} /* id = 0 reserved */,
    {.bitmap_index = 0, .adv_w = 416, .box_w = 27, .box_h = 26, .ofs_x = 0, .ofs_y = -3}
};

/*---------------------
 *  CHARACTER MAPPING
 *--------------------*/



/*Collect the unicode lists and glyph_id offsets*/
static const lv_font_fmt_txt_cmap_t cmaps[] =
{
    {
        .range_start = 59343, .range_length = 1, .glyph_id_start = 1,
        .unicode_list = NULL, .glyph_id_ofs_list = NULL, .list_length = 0, .type = LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY
    }
};



/*--------------------
 *  ALL CUSTOM DATA
 *--------------------*/

#if LVGL_VERSION_MAJOR == 8
/*Store all the custom data of the font*/
static  lv_font_fmt_txt_glyph_cache_t cache;
#endif

#if LVGL_VERSION_MAJOR >= 8
static const lv_font_fmt_txt_dsc_t font_dsc = {
#else
static lv_font_fmt_txt_dsc_t font_dsc = {
#endif
    .glyph_bitmap = glyph_bitmap,
    .glyph_dsc = glyph_dsc,
    .cmaps = cmaps,
    .kern_dsc = NULL,
    .kern_scale = 0,
    .cmap_num = 1,
    .bpp = 1,
    .kern_classes = 0,
    .bitmap_format = 0,
#if LVGL_VERSION_MAJOR == 8
    .cache = &cache
#endif

};



/*-----------------
 *  PUBLIC FONT
 *----------------*/

/*Initialize a public general font descriptor*/
#if LVGL_VERSION_MAJOR >= 8
const lv_font_t pixel_soul_ai_icon_26 = {
#else
lv_font_t pixel_soul_ai_icon_26 = {
#endif
    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,    /*Function pointer to get glyph's data*/
    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,    /*Function pointer to get glyph's bitmap*/
    .line_height = 26,          /*The maximum line height required by the font*/
    .base_line = 3,             /*Baseline measured from the bottom of the line*/
#if !(LVGL_VERSION_MAJOR == 6 && LVGL_VERSION_MINOR == 0)
    .subpx = LV_FONT_SUBPX_NONE,
#endif
#if LV_VERSION_CHECK(7, 4, 0) || LVGL_VERSION_MAJOR >= 8
    .underline_position = 0,
    .underline_thickness = 0,
#endif
    .static_bitmap = 0,
    .dsc = &font_dsc,          /*The custom font data. Will be accessed by `get_glyph_bitmap/dsc` */
#if LV_VERSION_CHECK(8, 2, 0) || LVGL_VERSION_MAJOR >= 9
    .fallback = NULL,
#endif
    .user_data = NULL,
};



#endif /*#if PIXEL_SOUL_AI_ICON_26*/
