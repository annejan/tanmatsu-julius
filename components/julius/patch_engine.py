#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: AGPL-3.0-only
"""Writes changed copies of a few Julius source files; the submodule stays
as upstream has it.

    patch_engine.py <julius/src> <output folder>

Each change is a text that must be in the upstream file exactly as many
times as the table says; if it is not, upstream changed and this stops. A
copy is written only when its content changes, so a configure step does not
compile it again. Prints the files it handles, one per line.

Why: stored pixels are 16-bit here (port/jl_pixel.h), and a few buffers
must be smaller or leave internal RAM. Each copy is compiled with
port/jl_pixel.h included first.
"""
import os
import re
import sys

# (text, replacement, count). count None: one or more. A text that starts
# with "re:" is a regular expression.
PATCHES = {
    "graphics/graphics.c": [
        ("    color_t *pixels;", "    pixel_t *pixels;", 1),
        ("canvas.pixels = system_create_framebuffer(width, height);",
         "canvas.pixels = (pixel_t *) system_create_framebuffer(width, height);", 1),
        ("sizeof(color_t)", "sizeof(pixel_t)", 4),
        ("&buffer[dy * width]", "&((pixel_t *) buffer)[dy * width]", 2),
        ("return &canvas.pixels[", "return (color_t *) &canvas.pixels[", 1),
        ("color_t *pixel = graphics_get_pixel(", "pixel_t *pixel = (pixel_t *) graphics_get_pixel(", 3),
        ("color_t *end_pixel", "pixel_t *end_pixel", 2),
        ("*pixel = color;", "*pixel = jl_pixel(color);", 2),
        # graphics_shade_rect()
        ("int r = (*pixel & 0xff0000) >> 16;", "int r = (*pixel >> 11) << 3;", 1),
        ("int g = (*pixel & 0xff00) >> 8;", "int g = ((*pixel >> 5) & 0x3f) << 2;", 1),
        ("int b = (*pixel & 0xff);", "int b = (*pixel & 0x1f) << 3;", 1),
        ("color_t new_pixel = (color_t) (grey << 16 | grey << 8 | grey);",
         "pixel_t new_pixel = jl_pixel((color_t) (grey << 16 | grey << 8 | grey));", 1),
    ],
    "graphics/video.c": [
        ("color_t *pixel = graphics_get_pixel(", "pixel_t *pixel = (pixel_t *) graphics_get_pixel(", 2),
        ("*pixel = pal[line[x]];", "*pixel = jl_pixel(pal[line[x]]);", 1),
        ("*pixel = ALPHA_OPAQUE | pal[line[(int)(x / scale)]];",
         "*pixel = jl_pixel(pal[line[(int)(x / scale)]]);", 1),
    ],
    "graphics/image.c": [
        (r"re:\bimage_data(_letter|_enemy)?\(", r"jl_image_data\1(", None),
        ("color_t *", "pixel_t *", None),
        ("sizeof(color_t)", "sizeof(pixel_t)", None),
        ("graphics_get_pixel(", "(pixel_t *) graphics_get_pixel(", None),
        ("*data != COLOR_SG2_TRANSPARENT", "*data != JL_TRANSPARENT", 5),
        ("*dst = color;", "*dst = jl_pixel(color);", None),
        ("& color;", "& jl_pixel(color);", None),
        ("&= color;", "&= jl_pixel(color);", None),
        ("& color_mask;", "& jl_pixel(color_mask);", None),
        # draw_compressed_blend_alpha(): 5-bit alpha on RGB565
        ("color_t alpha_dst = 256 - alpha;",
         "const uint32_t jl_alpha = alpha >> 3, alpha_dst = 32 - jl_alpha, jl_src = jl_pixel(color);", 1),
        ("color_t src_rb = (color & 0xff00ff) * alpha;", "const uint32_t src_rb = (jl_src & 0xF81F) * jl_alpha;", 1),
        ("color_t src_g = (color & 0x00ff00) * alpha;", "const uint32_t src_g = (jl_src & 0x07E0) * jl_alpha;", 1),
        ("(((src_rb + (d & 0xff00ff) * alpha_dst) & 0xff00ff00) |", "JL_BLEND_RB(src_rb, d, alpha_dst) |", 2),
        (r"re:\(\(src_g  \+ \(d & 0x00ff00\) \* alpha_dst\) & 0x00ff0000\)\) >> 8;",
         "JL_BLEND_G(src_g, d, alpha_dst);", 2),
        # image_draw_scaled_down(): the average is made of 24-bit colours
        ("color_t color = data[y * img->width + current_x];",
         "color_t color = jl_color(data[y * img->width + current_x]);", 1),
        ("*dst = color_average(img, data, x, y, scale_factor);",
         "*dst = jl_pixel(color_average(img, data, x, y, scale_factor));", 1),
    ],
    # The intro video has 324,262 nodes in its 16-bit Huffman trees, each a
    # malloc of 16 bytes: 5.2 MB and as many heap blocks. Here a node is 12
    # bytes and comes from blocks of 64 KB that go when the video closes.
    "core/smacker.c": [
        ("    int is_leaf;\n    uint16_t value;\n} huffnode16;", "    uint16_t is_leaf;\n    uint16_t value;\n} huffnode16;", 1),
        ("static void free_node16(huffnode16 *node)\n",
         "#define JL_NODE_BLOCK 65536\n"
         "static struct jl_node_block {\n"
         "    struct jl_node_block *next;\n"
         "    int used;\n"
         "    uint8_t bytes[JL_NODE_BLOCK - 2 * sizeof(void *)];\n"
         "} *jl_node_blocks;\n"
         "\n"
         "static huffnode16 *jl_node16_alloc(void)\n"
         "{\n"
         "    if (!jl_node_blocks || jl_node_blocks->used + sizeof(huffnode16) > sizeof(jl_node_blocks->bytes)) {\n"
         "        struct jl_node_block *block = (struct jl_node_block *) malloc(sizeof(struct jl_node_block));\n"
         "        if (!block) {\n"
         "            return NULL;\n"
         "        }\n"
         "        block->next = jl_node_blocks;\n"
         "        block->used = 0;\n"
         "        jl_node_blocks = block;\n"
         "    }\n"
         "    huffnode16 *node = (huffnode16 *) &jl_node_blocks->bytes[jl_node_blocks->used];\n"
         "    jl_node_blocks->used += sizeof(huffnode16);\n"
         "    memset(node, 0, sizeof(huffnode16));\n"
         "    return node;\n"
         "}\n"
         "\n"
         "static void jl_node16_free_all(void)\n"
         "{\n"
         "    while (jl_node_blocks) {\n"
         "        struct jl_node_block *next = jl_node_blocks->next;\n"
         "        free(jl_node_blocks);\n"
         "        jl_node_blocks = next;\n"
         "    }\n"
         "}\n"
         "\n"
         "static void free_node16(huffnode16 *node)\n", 1),
        ("(huffnode16 *) clear_malloc(sizeof(huffnode16))", "jl_node16_alloc()", 2),
        ("free(node);", "(void) node;", 3),
        ("            free(tree->escape_nodes[i]);\n", "", 1),
        ("    free_tree16(s->type_tree);\n", "    free_tree16(s->type_tree);\n    jl_node16_free_all();\n", 1),
    ],
    "core/image.c": [
        (r"re:\bcolor_t\b", "pixel_t", None),
        ("const pixel_t *image_data(int id)", "const pixel_t *jl_image_data(int id)", 1),
        ("const pixel_t *image_data_letter(int letter_id)", "const pixel_t *jl_image_data_letter(int letter_id)", 1),
        ("const pixel_t *image_data_enemy(int id)", "const pixel_t *jl_image_data_enemy(int id)", 1),
        # The pictures of the largest climate take 13,436,580 bytes as
        # 16-bit pixels, the largest enemy 1,046,514 (measured on the GOG
        # files). A file is read into the end of its buffer and converted
        # towards the start, so there is no second copy of it.
        ("#define MAIN_DATA_SIZE 30000000", "#define MAIN_DATA_SIZE 13700000", 1),
        ("#define EMPIRE_DATA_SIZE (2000*1000*4)", "#define EMPIRE_DATA_SIZE (2000*1000*2)", 1),
        ("#define ENEMY_DATA_SIZE 2400000", "#define ENEMY_DATA_SIZE 1150000", 1),
        # The scratch buffer now holds the index of the main pictures
        # (660,680 bytes) or one external picture (1,572,864 at most).
        ("#define SCRATCH_DATA_SIZE 12100000", "#define SCRATCH_DATA_SIZE 1600000", 1),
        # 668,700 bytes with a start value are .data, which is internal RAM.
        ("} data = {.current_climate = -1};", "} data;", 1),
        ("    data.empire_data = (pixel_t *) malloc(EMPIRE_DATA_SIZE);\n",
         "    data.current_climate = -1;\n", 1),
        ("if (!data.main_data || !data.empire_data || !data.enemy_data || !data.tmp_data) {",
         "if (!data.main_data || !data.enemy_data || !data.tmp_data) {", 1),
        ("    return ((c & 0x7c00) << 9) | ((c & 0x7000) << 4) |\n"
         "           ((c & 0x3e0) << 6)  | ((c & 0x380) << 1) |\n"
         "           ((c & 0x1f) << 3)   | ((c & 0x1c) >> 2);\n",
         "    return (pixel_t) (((c & 0x7fe0) << 1) | ((c & 0x0200) >> 4) | (c & 0x1f));\n", 1),
        # Where the last conversion stopped writing: jl_load_images() checks it.
        ("static void convert_images(image *images, int size, buffer *buf, pixel_t *dst)\n",
         "static pixel_t *jl_convert_end;\n"
         "\n"
         "static void convert_images(image *images, int size, buffer *buf, pixel_t *dst)\n", 1),
        ("        img->draw.uncompressed_length /= 2;\n    }\n}\n",
         "        img->draw.uncompressed_length /= 2;\n    }\n    jl_convert_end = dst;\n}\n", 1),
        ("static void load_empire(void)\n",
         "static int jl_load_images(const char *filename, image *images, int entries, pixel_t *dst, int capacity)\n"
         "{\n"
         "    uint8_t *bytes = (uint8_t *) dst;\n"
         "    int size = io_read_file_into_buffer(filename, MAY_BE_LOCALIZED, bytes, capacity);\n"
         "    if (!size) {\n"
         "        return 0;\n"
         "    }\n"
         "    uint8_t *raw = bytes + capacity - size;\n"
         "    memmove(raw, bytes, size);\n"
         "    buffer buf;\n"
         "    buffer_init(&buf, raw, size);\n"
         "    convert_images(images, entries, &buf, dst);\n"
         "    if ((uint8_t *) jl_convert_end > bytes + capacity) {\n"
         "        log_error(\"the pictures do not fit in memory\", filename, 0);\n"
         "        return 0;\n"
         "    }\n"
         "    return 1;\n"
         "}\n"
         "\n"
         "// The empire map is 4 MB: in memory only while something draws it.\n"
         "// The empire window draws it every frame.\n"
         "#define JL_EMPIRE_IDLE_FRAMES 150\n"
         "static int jl_empire_idle;\n"
         "static int jl_empire_failed;\n"
         "\n"
         "static void jl_free_empire(void)\n"
         "{\n"
         "    free(data.empire_data);\n"
         "    data.empire_data = 0;\n"
         "    jl_empire_failed = 0;\n"
         "}\n"
         "\n"
         "void jl_image_frame(void)\n"
         "{\n"
         "    if (data.empire_data && ++jl_empire_idle > JL_EMPIRE_IDLE_FRAMES) {\n"
         "        jl_free_empire();\n"
         "    }\n"
         "}\n"
         "\n"
         "static const pixel_t *jl_empire(void)\n"
         "{\n"
         "    jl_empire_idle = 0;\n"
         "    if (!data.empire_data && !jl_empire_failed) {\n"
         "        data.empire_data = (pixel_t *) malloc(EMPIRE_DATA_SIZE);\n"
         "        if (!data.empire_data) {\n"
         "            log_error(\"no memory for the empire map\", 0, 0);\n"
         "            jl_empire_failed = 1;\n"
         "            return 0;\n"
         "        }\n"
         "        int size = io_read_file_into_buffer(EMPIRE_555, MAY_BE_LOCALIZED, data.empire_data, EMPIRE_DATA_SIZE);\n"
         "        if (size != EMPIRE_DATA_SIZE) {\n"
         "            log_error(\"unable to load empire data\", EMPIRE_555, size);\n"
         "            free(data.empire_data);\n"
         "            data.empire_data = 0;\n"
         "            jl_empire_failed = 1;\n"
         "            return 0;\n"
         "        }\n"
         "        buffer buf;\n"
         "        buffer_init(&buf, (uint8_t *) data.empire_data, size);\n"
         "        convert_uncompressed(&buf, size, data.empire_data);\n"
         "    }\n"
         "    return data.empire_data;\n"
         "}\n"
         "\n"
         "static void load_empire(void)\n", 1),
        ("    int data_size = io_read_file_into_buffer(filename_bmp, MAY_BE_LOCALIZED, data.tmp_data, SCRATCH_DATA_SIZE);\n"
         "    if (!data_size) {\n"
         "        return 0;\n"
         "    }\n"
         "    buffer_init(&buf, data.tmp_data, data_size);\n"
         "    convert_images(data.main, MAIN_ENTRIES, &buf, data.main_data);\n",
         "    if (!jl_load_images(filename_bmp, data.main, MAIN_ENTRIES, data.main_data, MAIN_DATA_SIZE)) {\n"
         "        return 0;\n"
         "    }\n", 1),
        ("    int data_size = io_read_file_into_buffer(filename_bmp, MAY_BE_LOCALIZED, data.tmp_data, SCRATCH_DATA_SIZE);\n"
         "    if (!data_size) {\n"
         "        return 0;\n"
         "    }\n"
         "    buffer_init(&buf, data.tmp_data, data_size);\n"
         "    convert_images(data.enemy, ENEMY_ENTRIES, &buf, data.enemy_data);\n",
         "    if (!jl_load_images(filename_bmp, data.enemy, ENEMY_ENTRIES, data.enemy_data, ENEMY_DATA_SIZE)) {\n"
         "        return 0;\n"
         "    }\n", 1),
        ("    load_empire();\n", "    jl_free_empire();\n", 1),
        ("        return data.empire_data;\n", "        return jl_empire();\n", 1),
        # An external picture is converted where it was read. None of them
        # is compressed.
        ("pixel_t *dst = (pixel_t*) &data.tmp_data[4000000];", "pixel_t *dst = (pixel_t *) data.tmp_data;", 1),
        ("        convert_compressed(&buf, img->draw.data_length, dst);\n", "        return NULL;\n", 1),
    ],
}


def patch(name, text):
    for old, new, count in PATCHES[name]:
        if old.startswith("re:"):
            text, found = re.subn(old[3:], new, text)
        else:
            found = text.count(old)
            text = text.replace(old, new)
        if found == 0 or (count is not None and found != count):
            sys.exit(f"{name} changed upstream: {old!r} found {found} times, expected "
                     f"{'1 or more' if count is None else count}")
    return text


def main():
    src, out = sys.argv[1], sys.argv[2]
    for name in sorted(PATCHES):
        with open(os.path.join(src, name), encoding="utf-8", newline="") as f:
            text = patch(name, f.read().replace("\r\n", "\n"))
        path = os.path.join(out, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        try:
            with open(path, encoding="utf-8", newline="") as f:
                same = f.read() == text
        except OSError:
            same = False
        if not same:
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(text)
        print(name)


if __name__ == "__main__":
    main()
