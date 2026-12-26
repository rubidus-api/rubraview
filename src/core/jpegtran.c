#include "rubraview/core.h"
#include "rubraview/jpegtran.h"

#include <stdlib.h>
#include <string.h>
#include <setjmp.h>

/* The vendored libjpeg-turbo (owner decision D-5). Only this module
   includes it, per the RFC-0001 §8.1 one-module rule. It is used for
   coefficient-level work exclusively: no pixel ever passes through it,
   which is what keeps WIC the only pixel codec in the program. */
#include <stdio.h>
#include "jpeglib.h"
#include "transupp.h"
#include "jerror.h"

/* libjpeg reports errors by longjmp'ing out of its own call stack, so
   the error handler is replaced with one that comes back here instead
   of calling exit(). A viewer must survive a corrupt file. */
typedef struct jt_error_mgr {
    struct jpeg_error_mgr pub;
    jmp_buf escape;
} jt_error_mgr_t;

static void jt_error_exit(j_common_ptr cinfo) {
    jt_error_mgr_t *err = (jt_error_mgr_t*)cinfo->err;
    longjmp(err->escape, 1);
}

static void jt_output_message(j_common_ptr cinfo) {
    (void)cinfo;   /* a viewer does not write to stderr */
}

static JXFORM_CODE to_jxform(rubraview_jpegtran_op_t op) {
    switch (op) {
        case RUBRAVIEW_JPEGTRAN_ROT_90:     return JXFORM_ROT_90;
        case RUBRAVIEW_JPEGTRAN_ROT_180:    return JXFORM_ROT_180;
        case RUBRAVIEW_JPEGTRAN_ROT_270:    return JXFORM_ROT_270;
        case RUBRAVIEW_JPEGTRAN_FLIP_H:     return JXFORM_FLIP_H;
        case RUBRAVIEW_JPEGTRAN_FLIP_V:     return JXFORM_FLIP_V;
        case RUBRAVIEW_JPEGTRAN_TRANSPOSE:  return JXFORM_TRANSPOSE;
        case RUBRAVIEW_JPEGTRAN_TRANSVERSE: return JXFORM_TRANSVERSE;
        case RUBRAVIEW_JPEGTRAN_NONE:
        default:                            return JXFORM_NONE;
    }
}

bool rubraview_jpegtran_is_exact(rubraview_jpegtran_op_t op,
                                 int32_t width, int32_t height,
                                 int32_t mcu_width, int32_t mcu_height) {
    if (mcu_width <= 0 || mcu_height <= 0) return false;

    bool width_fits = (width % mcu_width) == 0;
    bool height_fits = (height % mcu_height) == 0;

    switch (op) {
        case RUBRAVIEW_JPEGTRAN_NONE:   return true;
        /* A horizontal flip mirrors columns of blocks, so only the width
           has to divide; the vertical flip is the mirror image of that. */
        case RUBRAVIEW_JPEGTRAN_FLIP_H: return width_fits;
        case RUBRAVIEW_JPEGTRAN_FLIP_V: return height_fits;
        /* Everything that turns the image needs both. */
        default: return width_fits && height_fits;
    }
}

bool rubraview_jpegtran_probe(proven_mem_view_t data_view,
                              int32_t *out_width, int32_t *out_height,
                              int32_t *out_mcu_width, int32_t *out_mcu_height) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    if (!data || size < 4) return false;

    struct jpeg_decompress_struct src;
    jt_error_mgr_t err;
    src.err = jpeg_std_error(&err.pub);
    err.pub.error_exit = jt_error_exit;
    err.pub.output_message = jt_output_message;

    if (setjmp(err.escape)) {
        jpeg_destroy_decompress(&src);
        return false;
    }

    jpeg_create_decompress(&src);
    jpeg_mem_src(&src, data, (unsigned long)size);
    if (jpeg_read_header(&src, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&src);
        return false;
    }

    /* The MCU size follows from the chroma sampling: 4:2:0 makes it
       16x16, 4:4:4 makes it 8x8. libjpeg works it out during
       jpeg_calc_output_dimensions, but the sampling factors are enough. */
    int h_max = 1, v_max = 1;
    for (int c = 0; c < src.num_components; ++c) {
        if (src.comp_info[c].h_samp_factor > h_max) h_max = src.comp_info[c].h_samp_factor;
        if (src.comp_info[c].v_samp_factor > v_max) v_max = src.comp_info[c].v_samp_factor;
    }

    if (out_width) *out_width = (int32_t)src.image_width;
    if (out_height) *out_height = (int32_t)src.image_height;
    if (out_mcu_width) *out_mcu_width = (int32_t)(DCTSIZE * h_max);
    if (out_mcu_height) *out_mcu_height = (int32_t)(DCTSIZE * v_max);

    jpeg_destroy_decompress(&src);
    return true;
}

/*
 * RV-156: our own growing destination. libjpeg's jpeg_mem_dest frees the
 * buffer it handed back once it has grown it, and keeps the new one where
 * only it can see; a damaged file that failed after that left the caller
 * freeing the old one twice. This one keeps the buffer where the error
 * path can free it.
 */
typedef struct jt_dest {
    struct jpeg_destination_mgr pub;
    unsigned char *buffer;
    size_t cap, used;
} jt_dest_t;

static void jt_dest_init(j_compress_ptr cinfo) {
    jt_dest_t *d = (jt_dest_t*)cinfo->dest;
    d->cap = 64u * 1024u;
    d->buffer = rubraview_alloc(d->cap);
    if (!d->buffer) ERREXIT1(cinfo, JERR_OUT_OF_MEMORY, 0);
    d->pub.next_output_byte = d->buffer;
    d->pub.free_in_buffer = d->cap;
}

static boolean jt_dest_grow(j_compress_ptr cinfo) {
    jt_dest_t *d = (jt_dest_t*)cinfo->dest;
    size_t cap = d->cap * 2u;
    unsigned char *grown = cap > d->cap ? rubraview_realloc(d->buffer, cap) : NULL;
    if (!grown) ERREXIT1(cinfo, JERR_OUT_OF_MEMORY, 1);
    d->pub.next_output_byte = grown + d->cap;
    d->pub.free_in_buffer = cap - d->cap;
    d->buffer = grown;
    d->cap = cap;
    return TRUE;
}

static void jt_dest_term(j_compress_ptr cinfo) {
    jt_dest_t *d = (jt_dest_t*)cinfo->dest;
    d->used = d->cap - d->pub.free_in_buffer;
}

/*
 * The part that calls into libjpeg, kept in a function of its own.
 *
 * libjpeg reports an error by longjmp'ing back to the setjmp above it,
 * and a local variable written before the setjmp and read after the jump
 * is undefined unless it is volatile. Keeping this frame small — nothing
 * in it but what libjpeg needs — is what makes that rule easy to hold to,
 * and MinGW's -Wclobbered is what pointed it out.
 */
static rubraview_jpegtran_result_t run_transform(proven_arena_t *arena,
                                                 proven_mem_view_t data_view,
                                                 JXFORM_CODE jxform, bool trim,
                                                 bool copy_markers, bool progressive,
                                                 bool optimise, int restart_rows, const uint32_t *crop) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    rubraview_jpegtran_result_t result = {
        .err = RUBRAVIEW_JPEGTRAN_ERR_CORRUPT,
        .data = PROVEN_LIT(""),
        .was_exact = true,
    };

    struct jpeg_decompress_struct src;
    struct jpeg_compress_struct dst;
    jt_error_mgr_t src_err, dst_err;
    jvirt_barray_ptr *coefficients = NULL;
    jvirt_barray_ptr *out_coefficients = NULL;
    jpeg_transform_info info;
    /* libjpeg writes the destination through a pointer, so it lives in
       memory rather than in a register and survives the longjmp; the two
       flags below do not, and are volatile for that reason. */
    jt_dest_t out = { .pub = { .init_destination = jt_dest_init, .empty_output_buffer = jt_dest_grow,
                               .term_destination = jt_dest_term } };
    volatile bool src_created = false, dst_created = false;

    proven_sys_mem_set(&info, 0, sizeof(info));
    info.transform = jxform;
    info.trim = trim;
    info.perfect = false;
    info.force_grayscale = false;
    info.crop = crop != NULL;
    if (crop) {   /* x, y, width, height: held inside the picture by the caller */
        info.crop_xoffset = crop[0]; info.crop_xoffset_set = JCROP_POS;
        info.crop_yoffset = crop[1]; info.crop_yoffset_set = JCROP_POS;
        info.crop_width = crop[2];   info.crop_width_set = JCROP_POS;
        info.crop_height = crop[3];  info.crop_height_set = JCROP_POS;
    }

    src.err = jpeg_std_error(&src_err.pub);
    src_err.pub.error_exit = jt_error_exit;
    src_err.pub.output_message = jt_output_message;
    dst.err = jpeg_std_error(&dst_err.pub);
    dst_err.pub.error_exit = jt_error_exit;
    dst_err.pub.output_message = jt_output_message;

    if (setjmp(src_err.escape) || setjmp(dst_err.escape)) {
        rubraview_free(out.buffer);
        if (dst_created) jpeg_destroy_compress(&dst);
        if (src_created) jpeg_destroy_decompress(&src);
        result.err = RUBRAVIEW_JPEGTRAN_ERR_CORRUPT;
        return result;
    }

    /* RV-414: "created" before it is: libjpeg takes its memory manager first and may fail after it, and its destroy goes by
       `mem`, which it clears before anything else. */
    src.mem = NULL;
    src_created = true;
    jpeg_create_decompress(&src);
    dst.mem = NULL;
    dst_created = true;
    jpeg_create_compress(&dst);

    jpeg_mem_src(&src, data, (unsigned long)size);

    /* §3.10: which markers survive is decided here — copying none is the
       privacy-clean strip, and it costs nothing because it is simply not
       asking for them. */
    if (copy_markers) jcopy_markers_setup(&src, JCOPYOPT_ALL);
    else jcopy_markers_setup(&src, JCOPYOPT_NONE);

    if (jpeg_read_header(&src, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_compress(&dst);
        jpeg_destroy_decompress(&src);
        result.err = RUBRAVIEW_JPEGTRAN_ERR_CORRUPT;
        return result;
    }

    if (!jtransform_request_workspace(&src, &info)) {
        jpeg_destroy_compress(&dst);
        jpeg_destroy_decompress(&src);
        result.err = RUBRAVIEW_JPEGTRAN_ERR_UNSUPPORTED;
        return result;
    }

    /* This is the whole point: coefficients in, coefficients out. No
       IDCT runs, so nothing is requantised and nothing is lost. */
    coefficients = jpeg_read_coefficients(&src);
    if (!coefficients) {
        jpeg_destroy_compress(&dst);
        jpeg_destroy_decompress(&src);
        result.err = RUBRAVIEW_JPEGTRAN_ERR_CORRUPT;
        return result;
    }

    jpeg_copy_critical_parameters(&src, &dst);
    out_coefficients = jtransform_adjust_parameters(&src, &dst, coefficients, &info);
    /* RV-108: the same coefficients, written in passes from coarse to fine. */
    if (progressive) jpeg_simple_progression(&dst);
    /* RV-140: tables made for this picture's own coefficients; a marker every N rows of blocks. */
    if (optimise) dst.optimize_coding = TRUE;
    if (restart_rows > 0) dst.restart_in_rows = restart_rows;

    dst.dest = &out.pub;
    jpeg_write_coefficients(&dst, out_coefficients);
    jcopy_markers_execute(&src, &dst, copy_markers ? JCOPYOPT_ALL : JCOPYOPT_NONE);
    jtransform_execute_transform(&src, &dst, coefficients, &info);

    jpeg_finish_compress(&dst);
    jpeg_destroy_compress(&dst);
    dst_created = false;
    jpeg_finish_decompress(&src);
    jpeg_destroy_decompress(&src);
    src_created = false;

    size_t out_size = out.used;
    proven_result_mem_mut_t res = proven_arena_alloc(arena, out_size + 1);
    if (!proven_is_ok(res.err)) {
        rubraview_free(out.buffer);
        result.err = RUBRAVIEW_JPEGTRAN_ERR_OUT_OF_MEMORY;
        return result;
    }
    char *copy = (char*)(void*)res.value.ptr;
    proven_sys_mem_copy(copy, out.buffer, out_size);
    copy[out_size] = '\0';
    rubraview_free(out.buffer);

    result.err = RUBRAVIEW_JPEGTRAN_OK;
    result.data = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)copy, .size = out_size };
    return result;
}

/* Everything that can be decided without libjpeg is decided here, before
   the frame that longjmp can jump back into. */
static rubraview_jpegtran_result_t transform(proven_arena_t *arena,
                                             const uint8_t *data, size_t size,
                                             rubraview_jpegtran_op_t op,
                                             rubraview_jpegtran_edge_t edge_policy,
                                             bool copy_markers) {
    rubraview_jpegtran_result_t result = {
        .err = RUBRAVIEW_JPEGTRAN_ERR_NOT_A_JPEG,
        .data = PROVEN_LIT(""),
        .was_exact = true,
    };
    if (!arena || !data || size < 4) return result;
    if (data[0] != 0xFF || data[1] != 0xD8) return result;

    int32_t width = 0, height = 0, mcu_w = 0, mcu_h = 0;
    if (!rubraview_jpegtran_probe(rubraview_mem_view(data, size), &width, &height, &mcu_w, &mcu_h)) {
        result.err = RUBRAVIEW_JPEGTRAN_ERR_CORRUPT;
        return result;
    }

    bool exact = rubraview_jpegtran_is_exact(op, width, height, mcu_w, mcu_h);
    if (!exact && edge_policy == RUBRAVIEW_JPEGTRAN_REFUSE_IF_INEXACT) {
        result.err = RUBRAVIEW_JPEGTRAN_ERR_INEXACT;
        return result;
    }

    result = run_transform(arena, rubraview_mem_view(data, size), to_jxform(op),
                           edge_policy == RUBRAVIEW_JPEGTRAN_TRIM, copy_markers, false, false, 0, NULL);
    if (result.err == RUBRAVIEW_JPEGTRAN_OK) result.was_exact = exact;
    return result;
}

rubraview_jpegtran_result_t rubraview_jpegtran_apply(proven_arena_t *arena,
                                                     proven_mem_view_t data_view,
                                                     rubraview_jpegtran_op_t op,
                                                     rubraview_jpegtran_edge_t edge_policy,
                                                     bool privacy_clean) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    return transform(arena, data, size, op, edge_policy, !privacy_clean);
}

rubraview_jpegtran_result_t rubraview_jpegtran_progressive(proven_arena_t *arena,
                                                           proven_mem_view_t data_view) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    return run_transform(arena, rubraview_mem_view(data, size), JXFORM_NONE, false, true, true, false, 0, NULL);
}

rubraview_jpegtran_result_t rubraview_jpegtran_rewrite(proven_arena_t *arena, proven_mem_view_t data_view,
                                                       bool progressive, bool optimise, int32_t restart_rows, bool keep_markers) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    if (restart_rows < 0) restart_rows = 0;
    if (restart_rows > 64) restart_rows = 64;
    return run_transform(arena, rubraview_mem_view(data, size), JXFORM_NONE, false, keep_markers, progressive, optimise, (int)restart_rows, NULL);
}

rubraview_jpegtran_result_t rubraview_jpegtran_crop(proven_arena_t *arena, proven_mem_view_t data_view,
                                                    int32_t x, int32_t y, int32_t width, int32_t height) {
    rubraview_jpegtran_result_t bad = { .err = RUBRAVIEW_JPEGTRAN_ERR_NOT_A_JPEG, .data = PROVEN_LIT(""), .was_exact = true };
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    if (!arena || !data || data_view.size < 4 || data[0] != 0xFF || data[1] != 0xD8) return bad;
    int32_t w = 0, h = 0, mw = 0, mh = 0;
    bad.err = RUBRAVIEW_JPEGTRAN_ERR_CORRUPT;
    if (!rubraview_jpegtran_probe(data_view, &w, &h, &mw, &mh)) return bad;
    bad.err = RUBRAVIEW_JPEGTRAN_ERR_UNSUPPORTED;
    if (x < 0 || y < 0 || width < 1 || height < 1 || width > w || height > h || x > w - width || y > h - height) return bad;
    const uint32_t crop[4] = { (uint32_t)x, (uint32_t)y, (uint32_t)width, (uint32_t)height };
    return run_transform(arena, data_view, JXFORM_NONE, false, true, false, true, 0, crop);
}

rubraview_jpegtran_result_t rubraview_jpegtran_strip_metadata(proven_arena_t *arena,
                                                              proven_mem_view_t data_view) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    /* No transform, and no markers copied: the coefficients pass
       straight through and the metadata does not. */
    return transform(arena, data, size, RUBRAVIEW_JPEGTRAN_NONE,
                     RUBRAVIEW_JPEGTRAN_KEEP_EDGE, false);
}
