# Derived from include/rubraview/version.h rather than written again
# here: a version in two places is a version that eventually disagrees
# with itself, and then a bug report cannot say which build it came from.
VERSION := $(shell sed -n 's/^#define RUBRAVIEW_VERSION_STRING "\(.*\)".*/\1/p' include/rubraview/version.h)
EXE_NAME := rubraview-v$(VERSION).exe
PROBE_NAME := rubraview-mfprobe-v$(VERSION).exe

# proven_c_lib's headers (v0.149.0: io, fmt, float and fs beside the base, RV-396), for every part built on it.
PROVEN_API = -Ivendor/proven/include -Ivendor/proven/platform -Ivendor/proven/io/include -Ivendor/proven/fmt/include \
             -Ivendor/proven/float/include -Ivendor/proven/fs/include -Ivendor/proven/fs/platform -Ivendor/proven/crypto/include

CC ?= gcc
CFLAGS ?= -std=c23 -Wall -Wextra -pedantic -Werror -Iinclude -Ivendor/fultaarc/include $(PROVEN_API) -g -fsanitize=address,undefined
LDFLAGS ?= -lm -lpthread

SRCS_CORE = src/core/number.c src/core/subbox.c src/core/thumb.c src/core/thumbq.c src/core/textedit.c src/core/pixbuf.c src/core/color.c src/core/resample.c src/core/filter.c src/core/path.c src/core/safesave.c src/core/sort.c \
            src/core/utf8.c src/core/glob.c src/core/ini.c src/core/nfc.c src/core/encoding.c \
            src/core/viewport.c src/core/tiles.c src/core/screencopy.c src/core/layout.c src/core/comicinfo.c \
            src/core/lru.c src/core/exif.c src/core/keymap.c src/core/keyseq.c src/core/keyview.c src/core/keysuggest.c src/core/ocrtext.c src/core/keycard.c src/core/slideshow.c src/core/batch.c \
            src/core/playlist.c src/core/compositor.c src/core/transform.c src/core/ui_input.c src/core/ui_box.c src/core/ui_menu.c src/core/ui_chrome.c src/core/ui_edgenav.c src/core/ui_navbox.c src/core/ui_listwin.c src/core/ui_scrollbar.c src/core/ui_subwin.c src/core/ui_ctxmenu.c src/core/ui_chooser.c src/core/ui_slidepop.c src/core/action_words.c src/core/matroska.c src/core/mp4.c src/core/ui_eqwin.c src/core/ui_card.c src/core/progress.c src/core/repeat.c src/core/audio_chain.c src/core/ui_virtual.c src/core/filmstrip.c src/core/picker.c src/core/favorites.c src/core/fileinfo.c src/core/detail.c src/core/aspect.c src/core/notices_text.c src/core/default_keymap.c src/core/history.c src/core/pagesource.c src/core/precache.c src/core/animation.c src/core/apng.c src/core/shellreq.c src/core/shellverbs.c src/core/fileprops.c src/core/arcedit.c src/core/edit.c src/core/export.c src/core/batchrun.c src/core/resample_mt.c src/core/jpegtran.c src/core/webp_write.c src/core/avif_read.c src/core/bigtiff.c src/core/ui_panel.c src/core/filemanage.c src/core/settings.c src/core/settings_doc.c src/core/default_settings_doc.c src/core/ui_settings.c src/core/boxes_doc.c src/core/default_boxes_doc.c src/core/subtitle.c src/core/subwrite.c src/core/vobsub.c src/core/pgs.c src/core/tags.c src/core/music.c src/core/help.c src/core/playback.c src/core/audio_dsp.c src/core/lyrics.c src/core/mediaclock.c src/core/ui_actions.c src/core/lang.c src/core/textenc.c src/core/textview.c src/core/effects.c src/core/classify.c src/core/putqueue.c src/core/fontspec.c src/core/memory.c src/core/keepinfo.c src/core/tonemap.c src/core/plugin.c src/core/stream.c src/core/gmic.c src/core/ffilter.c src/core/media_host.c src/core/media_head.c src/core/adpcm.c src/core/lyricsearch.c src/core/filmcache.c src/core/keyboard.c src/core/archive_job.c src/core/dragout.c src/core/basket.c src/core/heldq.c src/core/log.c src/core/fileop.c src/core/vgrade.c src/core/jobwire.c src/core/jobnote.c src/core/editctl.c src/core/choose.c src/core/colourpick.c src/core/qoi.c src/core/areasel.c src/core/dupes.c src/core/xmpside.c src/core/xthumb.c src/core/exifedit.c src/core/jsonscan.c src/core/plugfetch.c src/core/winsizes.c src/core/lyricbox.c src/core/noticelist.c src/core/readjob.c src/core/theme.c src/core/fhistory.c src/core/iogov.c src/core/decodeq.c

# Standalone reusable file browser module (proven-only, compiled without -Iinclude).
SRCS_FB = src/fb/fb_fs_proven.c src/fb/fb_path.c src/fb/fb_browser.c src/fb/fb_choose.c src/fb/fb_ops.c
FB_CFLAGS = -std=c23 -Wall -Wextra -pedantic -Werror -Iinclude/rvfb $(PROVEN_API) -g -fsanitize=address,undefined
FB_OBJS = $(patsubst src/fb/%.c,build/rvfb/%.o,$(SRCS_FB))
# FultaArc (MIT; vendor/fultaarc, D-74) reads and writes every archive: ZIP,
# 7z and RAR 2.0-7.0, with the decoders it vendors itself (LZMA SDK, miniz,
# bzip2, zstd). It is built once as a static library, with its own flags and
# on this project's vendor/proven (the same snapshot it is written against):
# warnings off because it is not our code, sanitisers on because it parses
# untrusted input. The alignment check alone is off for the LZMA SDK, which
# reads 32- and 64-bit fields straight out of a byte buffer by design.
FULTA = vendor/fultaarc
FULTA_INCLUDES = -I$(FULTA)/include -I$(FULTA)/src $(PROVEN_API) \
                 -I$(FULTA)/vendor/lzma -I$(FULTA)/vendor/miniz -I$(FULTA)/vendor/bzip2 -I$(FULTA)/vendor/zstd \
                 -I$(FULTA)/vendor/bzip2_alz
FULTA_MINIZ_DEF = -DMINIZ_NO_STDIO -DMINIZ_NO_TIME -DMINIZ_NO_ARCHIVE_APIS -DMINIZ_NO_ARCHIVE_WRITING_APIS -DMINIZ_NO_ZLIB_COMPATIBLE_NAMES
FULTA_OWN_SRCS = $(wildcard $(FULTA)/src/core/*.c $(FULTA)/src/codec/*.c $(FULTA)/src/crypto/*.c $(FULTA)/src/text/*.c \
                   $(FULTA)/src/platform/*.c $(FULTA)/src/zip/*.c $(FULTA)/src/7z/*.c $(FULTA)/src/write/*.c \
                   $(FULTA)/src/rar/*.c $(FULTA)/src/rar/codec/*.c $(FULTA)/src/rar/rar15/*.c $(FULTA)/src/rar/rar15_enc/*.c \
                   $(FULTA)/src/alz/*.c $(FULTA)/src/egg/*.c $(FULTA)/src/azo/*.c $(FULTA)/src/filter/*.c \
                   $(FULTA)/src/tar/*.c $(FULTA)/src/ar/*.c $(FULTA)/src/cpio/*.c $(FULTA)/src/iso/*.c \
                   $(FULTA)/src/cab/*.c $(FULTA)/src/udf/*.c $(FULTA)/src/lha/*.c $(FULTA)/src/lha/lhadec/src/*.c)
FULTA_LZMA_SRCS = $(wildcard $(FULTA)/vendor/lzma/*.c)
FULTA_BZ_SRCS = $(addprefix $(FULTA)/vendor/bzip2/,bzlib.c decompress.c compress.c blocksort.c huffman.c crctable.c randtable.c)
# ALZ's own bzip2: the decoder's files, built under other names (FultaArc's Makefile, BZA_SRCS).
FULTA_BZA_SRCS = $(addprefix $(FULTA)/vendor/bzip2_alz/,bzlib.c decompress.c huffman.c crctable.c randtable.c)
FULTA_OTHER_SRCS = $(FULTA)/vendor/miniz/miniz.c $(FULTA)/vendor/zstd/zstd.c
FULTA_SRCS = $(FULTA_OWN_SRCS) $(FULTA_LZMA_SRCS) $(FULTA_BZ_SRCS) $(FULTA_BZA_SRCS) $(FULTA_OTHER_SRCS)
FULTA_OBJS = $(patsubst $(FULTA)/%.c,build/fulta/%.o,$(FULTA_SRCS))
FULTA_OBJS_WIN = $(patsubst $(FULTA)/%.c,build/fulta-win/%.o,$(FULTA_SRCS))
FULTA_LIB = build/libfultaarc.a
FULTA_LIB_WIN = build/libfultaarc-win.a
FULTA_VENDOR_DEF = -DZ7_ST -DBZ_NO_STDIO -DZSTD_NO_TRACE $(FULTA_MINIZ_DEF)

# libjpeg-turbo (IJG + BSD-3) supplies the DCT-coefficient API that
# rotates a JPEG without decoding it (owner decision D-5, RV-069). Same
# treatment as the other two: warnings off, sanitisers on. jconfig.h and
# jconfigint.h are hand-written for this build — upstream generates them
# with CMake, which this project does not use.
JPEG_INCLUDE = -Ivendor/libjpeg-turbo
# libwebp (BSD-3-Clause, R015) writes WebP, which Windows cannot (RV-109,
# D-106). Unmodified and built without a config.h: C and SSE2 on x86-64,
# no threads. As a library: the linker takes what webp_write.c refers to.
WEBP_INCLUDE = -Ivendor/libwebp
WEBP_SRCS = $(wildcard vendor/libwebp/src/enc/*.c vendor/libwebp/src/dec/*.c vendor/libwebp/src/dsp/*.c \
              vendor/libwebp/src/utils/*.c vendor/libwebp/src/mux/*.c vendor/libwebp/sharpyuv/*.c)
WEBP_OBJS = $(patsubst vendor/libwebp/%.c,build/libwebp/%.o,$(WEBP_SRCS))
WEBP_OBJS_WIN = $(patsubst vendor/libwebp/%.c,build/libwebp-win/%.o,$(WEBP_SRCS))
WEBP_LIB = build/libwebp.a
WEBP_LIB_WIN = build/libwebp-win.a
# dav1d (BSD-2-Clause, R016) decodes AV1 and libavif (BSD-2-Clause, R017)
# reads the AVIF container round it (RV-110, D-107). Both unmodified. dav1d
# is built from its C code alone — no assembly (owner, 2026-10-12) — with
# the flags its own meson build uses; config.h and vcs_version.h are written
# for this build, as meson would generate them. Its *_tmpl.c files are
# built twice, for 8-bit and for 10/12-bit pictures.
DAV1D_INCLUDE = -Ivendor/dav1d/config -Ivendor/dav1d -Ivendor/dav1d/include -Ivendor/dav1d/include/dav1d
DAV1D_FLAGS = -std=c99 -O2 -w -DNDEBUG -D_GNU_SOURCE -fomit-frame-pointer -ffast-math
DAV1D_TMPL = $(wildcard vendor/dav1d/src/*_tmpl.c)
DAV1D_PLAIN = $(filter-out $(DAV1D_TMPL),$(wildcard vendor/dav1d/src/*.c))
DAV1D_OBJS = $(patsubst vendor/dav1d/src/%.c,build/dav1d/%.o,$(DAV1D_PLAIN)) \
             $(patsubst vendor/dav1d/src/%.c,build/dav1d/8/%.o,$(DAV1D_TMPL)) \
             $(patsubst vendor/dav1d/src/%.c,build/dav1d/16/%.o,$(DAV1D_TMPL))
DAV1D_OBJS_WIN = $(patsubst build/dav1d/%,build/dav1d-win/%,$(DAV1D_OBJS)) build/dav1d-win/win32/thread.o
AVIF_INCLUDE = -Ivendor/libavif/include
AVIF_FLAGS = -std=gnu11 -O2 -w -DAVIF_CODEC_DAV1D=1 $(AVIF_INCLUDE) -Ivendor/libavif/third_party/libyuv/include -Ivendor/dav1d/include
AVIF_SRCS = $(wildcard vendor/libavif/src/*.c vendor/libavif/third_party/libyuv/source/*.c)
AVIF_OBJS = $(patsubst vendor/libavif/%.c,build/libavif/%.o,$(AVIF_SRCS))
AVIF_OBJS_WIN = $(patsubst vendor/libavif/%.c,build/libavif-win/%.o,$(AVIF_SRCS))
AVIF_LIB = build/libavif.a
AVIF_LIB_WIN = build/libavif-win.a
FFMPEG_INCLUDE = -Ivendor/ffmpeg/include
# Five of the .c files upstream are not translation units at all: they
# are colour-conversion bodies #included several times with different
# macros. jstdhuff.c is the same. They must not be compiled on their own.
JPEG_FRAGMENTS = vendor/libjpeg-turbo/jccolext.c vendor/libjpeg-turbo/jdcolext.c \
                 vendor/libjpeg-turbo/jdcol565.c vendor/libjpeg-turbo/jdmrgext.c \
                 vendor/libjpeg-turbo/jdmrg565.c vendor/libjpeg-turbo/jstdhuff.c
JPEG_SRCS = $(filter-out $(JPEG_FRAGMENTS),$(wildcard vendor/libjpeg-turbo/*.c))
JPEG_OBJS = $(patsubst vendor/libjpeg-turbo/%.c,build/libjpeg/%.o,$(JPEG_SRCS))
JPEG_OBJS_WIN = $(patsubst vendor/libjpeg-turbo/%.c,build/libjpeg-win/%.o,$(JPEG_SRCS))

# libjpeg-turbo 3.x chooses sample precision at run time, which it
# implements by compiling one set of sources three times with different
# BITS_IN_JSAMPLE. Those builds are what define j12*/j16* — the library
# does not link without them, even for a program that only ever touches
# 8-bit JPEGs.
JPEG16_NAMES = jcapistd jccolor jcdiffct jclossls jcmainct jcprepct jcsample \
               jdapistd jdcolor jddiffct jdlossls jdmainct jdpostct jdsample jutils
JPEG12_NAMES = $(JPEG16_NAMES) jccoefct jcdctmgr jdcoefct jddctmgr jdmerge \
               jfdctfst jfdctint jidctflt jidctfst jidctint jidctred jquant1 jquant2
JPEG12_OBJS = $(patsubst %,build/libjpeg12/%.o,$(JPEG12_NAMES))
JPEG16_OBJS = $(patsubst %,build/libjpeg16/%.o,$(JPEG16_NAMES))
JPEG12_OBJS_WIN = $(patsubst %,build/libjpeg12-win/%.o,$(JPEG12_NAMES))
JPEG16_OBJS_WIN = $(patsubst %,build/libjpeg16-win/%.o,$(JPEG16_NAMES))

# proven_c_lib, whole, as a static library (FultaArc uses more of it than the
# viewer does; the linker takes what is referred to). Without -pedantic:
# float_decimal.c uses unsigned __int128 for its exact arithmetic. With
# proven_crypto (crypto/, since v0.113.0) for SHA-256 (FultaArc's 7z and
# AES keys, the viewer's plugins) and proven_fs; not codec, net, math, locale or regex, which
# nothing here calls (D-328, D-329).
PROVEN_SRCS = $(wildcard vendor/proven/src/proven/*.c vendor/proven/platform/*.c \
                         vendor/proven/io/src/*.c vendor/proven/fmt/src/*.c vendor/proven/float/src/*.c \
                         vendor/proven/fs/src/*.c vendor/proven/fs/platform/*.c \
                         vendor/proven/crypto/src/*.c vendor/proven/crypto/platform/*.c)
PROVEN_INCLUDES = $(PROVEN_API) -Ivendor/proven/crypto/platform
PROVEN_OBJS = $(patsubst vendor/proven/%.c,build/proven/%.o,$(PROVEN_SRCS))
PROVEN_OBJS_WIN = $(patsubst vendor/proven/%.c,build/proven-win/%.o,$(PROVEN_SRCS))
PROVEN_LIB = build/libproven.a
PROVEN_LIB_WIN = build/libproven-win.a

build/proven/%.o: vendor/proven/%.c
	@mkdir -p $(dir $@)
	$(CC) -std=c23 -O2 -w $(PROVEN_INCLUDES) -g -fsanitize=address,undefined -c $< -o $@

$(PROVEN_LIB): $(PROVEN_OBJS)
	@rm -f $@
	$(AR) rcs $@ $^

# Portable logic layered on the PAL; compiled into both builds.
SRCS_PAL_COMMON = src/pal/pal_fs_common.c

# Host (Linux) PAL: real POSIX filesystem and clock, inert stubs for the
# window/render/image backends that only exist on Windows.
SRCS_PAL_HOST = src/pal/host/pal_fs_posix.c \
                src/pal/host/pal_time_posix.c \
                src/pal/host/pal_file_dialog_host.c \
                src/pal/host/pal_process_posix.c

# Windows PAL: Win32, Direct2D, and WIC backends.
SRCS_PAL_WIN32 = src/pal/win32/pal_fs_win32.c \
                 src/pal/win32/pal_child_win32.c \
                 src/pal/win32/pal_time_win32.c \
                 src/pal/win32/pal_window_win32.c \
                 src/pal/win32/pal_dragout_win32.c \
                 src/pal/win32/pal_wallpaper_win32.c \
                 src/pal/win32/pal_render_d2d.c \
                 src/pal/win32/pal_image_wic.c \
                 src/pal/win32/pal_thumbs_win32.c \
                 src/pal/win32/pal_tiles_win32.c \
                 src/pal/win32/pal_gpu_resample_win32.c \
                 src/pal/win32/pal_file_dialog_win32.c \
                 src/pal/win32/pal_media_mf.c \
                 src/pal/win32/pal_audio_wasapi.c \
                 src/pal/win32/pal_media_win32.c \
                 src/pal/win32/pal_media_ffmpeg.c \
                 src/pal/win32/pal_hdr_d3d11.c \
                 src/pal/win32/pal_vgrade_d3d11.c \
                 src/pal/win32/pal_plugin_win32.c \
                 src/pal/win32/pal_ocr_win32.c \
                 src/pal/win32/pal_gmic_win32.c \
                 src/pal/win32/pal_ffilter_win32.c src/pal/win32/pal_media_host.c \
                 src/pal/win32/pal_process_win32.c src/pal/win32/pal_filmcache_win32.c \
                 src/pal/win32/pal_shellmenu_win32.c src/pal/win32/pal_fileop_win32.c \
                 src/pal/win32/pal_shellverbs_win32.c src/pal/win32/pal_shellhost_win32.c src/pal/win32/pal_fileprops_win32.c \
                 src/pal/win32/pal_security_win32.c src/pal/win32/pal_http_win32.c src/pal/win32/pal_net_win32.c

SRCS_APP = src/app/main.c src/app/area.c src/app/arcfetch.c src/app/choose.c src/app/fb_adapter.c src/app/keycard.c src/app/lyricsnet.c src/app/dlgpage.c src/app/dragout.c src/app/media.c src/app/player.c src/app/subtitles.c src/app/editwin.c src/app/batchwin.c src/app/pickerwin.c src/app/lists.c src/app/settingswin.c src/app/fontpick.c src/app/chooser.c src/app/settings_keys.c src/app/infowin.c src/app/textpage.c src/app/headless.c src/app/opening.c src/app/render.c src/app/textview.c src/app/popups.c src/app/chrome.c src/app/filework.c src/app/pagesave.c src/app/toolbox.c src/app/panel.c src/app/fileswin.c src/app/actions.c src/app/pointer.c src/app/pickernav.c src/app/diagnostics.c src/app/pagetiles.c src/app/wheelstrip.c src/app/timers.c src/app/view.c src/app/startup.c src/app/boxdrag.c src/app/pages.c src/app/anim.c src/app/navigate.c src/app/shutdown.c src/app/frame.c src/app/events.c src/app/cmdline.c src/app/appstart.c src/app/scrollbars.c src/app/shapes.c src/app/archwork.c src/app/logwin.c src/app/filejob.c src/app/arcadd.c src/app/progresscard.c src/app/filmadjust.c src/app/extractwin.c src/app/listbook.c src/app/listwalk.c src/app/viewread.c src/app/arclist.c src/app/ocrchild.c src/app/navbox.c src/app/explorermenu.c src/app/propswin.c src/app/propsec.c src/app/propsver.c src/app/clashui.c src/app/jobproc.c src/app/editbox.c src/app/packwin.c src/app/foldercard.c src/app/sizecard.c src/app/lyricbox.c src/app/noticebox.c src/app/undohist.c src/app/fhistfs.c src/app/themes.c src/app/basketarc.c src/app/cpick.c src/app/dupwin.c src/app/rating.c src/app/exifwork.c src/app/toolget.c src/app/iogov_rt.c src/app/decodepool.c

TEST_BINS = build/tests/test_pixbuf build/tests/test_color build/tests/test_resample build/tests/test_filters build/tests/test_path build/tests/test_number build/tests/test_subbox build/tests/test_thumb build/tests/test_thumbq build/tests/test_textedit build/tests/test_sort \
            build/tests/test_utf8 build/tests/test_glob build/tests/test_ini build/tests/test_nfc build/tests/test_encoding \
            build/tests/test_viewport build/tests/test_tiles build/tests/test_screencopy build/tests/test_layout build/tests/test_archives build/tests/test_comicinfo \
            build/tests/test_lru build/tests/test_exif build/tests/test_keymap build/tests/test_keyseq build/tests/test_keyview build/tests/test_keysuggest build/tests/test_ocrtext build/tests/test_keycard build/tests/test_slideshow build/tests/test_batch \
            build/tests/test_playlist build/tests/test_pal_fs build/tests/test_pal_time build/tests/test_compositor build/tests/test_transform build/tests/test_ui_input build/tests/test_ui_box build/tests/test_ui_chrome build/tests/test_ui_edgenav build/tests/test_ui_navbox build/tests/test_ui_listwin build/tests/test_ui_scrollbar build/tests/test_ui_subwin build/tests/test_ui_ctxmenu build/tests/test_ui_chooser build/tests/test_ui_slidepop build/tests/test_matroska build/tests/test_mp4 build/tests/test_ui_eqwin build/tests/test_ui_card build/tests/test_progress build/tests/test_repeat build/tests/test_audio_chain build/tests/test_ui_browse build/tests/test_favorites build/tests/test_fileinfo build/tests/test_detail build/tests/test_aspect build/tests/test_default_keymap build/tests/test_history build/tests/test_pagesource build/tests/test_precache build/tests/test_animation build/tests/test_apng build/tests/test_shellreq build/tests/test_shellverbs build/tests/test_fileprops build/tests/test_arcedit build/tests/test_edit build/tests/test_export build/tests/test_batchrun build/tests/test_resample_mt build/tests/test_jpegtran build/tests/test_webp_write build/tests/test_avif_read build/tests/test_bigtiff build/tests/test_ui_panel build/tests/test_filemanage build/tests/test_settings build/tests/test_settings_doc build/tests/test_ui_settings build/tests/test_boxes_doc build/tests/test_subtitle build/tests/test_subwrite build/tests/test_vobsub build/tests/test_pgs build/tests/test_tags build/tests/test_music build/tests/test_help build/tests/test_playback build/tests/test_audio_dsp build/tests/test_lyrics build/tests/test_mediaclock build/tests/test_lang build/tests/test_textenc build/tests/test_textview build/tests/test_effects build/tests/test_classify build/tests/test_putqueue build/tests/test_fontspec build/tests/test_memory build/tests/test_keepinfo build/tests/test_tonemap build/tests/test_plugin build/tests/test_gmic build/tests/test_ffilter build/tests/test_media_host build/tests/test_media_head build/tests/test_lyricsearch build/tests/test_filmcache build/tests/test_keyboard build/tests/test_archive_job build/tests/test_dragout build/tests/test_basket build/tests/test_heldq build/tests/test_log build/tests/test_fileop build/tests/test_vgrade build/tests/test_jobwire build/tests/test_jobnote build/tests/test_editctl build/tests/test_choose build/tests/test_colourpick build/tests/test_qoi build/tests/test_areasel build/tests/test_dupes build/tests/test_xmpside build/tests/test_xthumb build/tests/test_exifedit build/tests/test_plugfetch build/tests/test_winsizes build/tests/test_lyricbox build/tests/test_noticelist build/tests/test_readjob build/tests/test_listwalk build/tests/test_theme build/tests/test_fhistory build/tests/test_safesave build/tests/test_iogov build/tests/test_decodeq build/tests/test_rvfb

.PHONY: rvfb-win all test test-area fuzz-smoke check clean win64 package store mfprobe menu-probe dragout-probe thumb-probe

all: test

build/fulta/vendor/lzma/%.o: $(FULTA)/vendor/lzma/%.c
	@mkdir -p $(dir $@)
	$(CC) -std=c11 -O2 -w $(FULTA_VENDOR_DEF) $(FULTA_INCLUDES) -g -fsanitize=address,undefined -fno-sanitize=alignment -c $< -o $@

build/fulta/vendor/bzip2_alz/%.o: $(FULTA)/vendor/bzip2_alz/%.c
	@mkdir -p $(dir $@)
	$(CC) -std=c11 -O2 -w $(FULTA_VENDOR_DEF) -include $(FULTA)/vendor/bzip2_alz/alz_bzip2_rename.h -I$(FULTA)/vendor/bzip2_alz -g -fsanitize=address,undefined -c $< -o $@

build/fulta/vendor/%.o: $(FULTA)/vendor/%.c
	@mkdir -p $(dir $@)
	$(CC) -std=c11 -O2 -w $(FULTA_VENDOR_DEF) $(FULTA_INCLUDES) -g -fsanitize=address,undefined -c $< -o $@

# LHA's clean-room decoder takes FultaArc's shim first, as FultaArc's own Makefile builds it (LHADEC_SHIM).
build/fulta/src/lha/lhadec/src/%.o: $(FULTA)/src/lha/lhadec/src/%.c
	@mkdir -p $(dir $@)
	$(CC) -std=c23 -O2 -w $(FULTA_VENDOR_DEF) -include $(FULTA)/src/lha/lhadec_shim.h $(FULTA_INCLUDES) -g -fsanitize=address,undefined -c $< -o $@

build/fulta/src/%.o: $(FULTA)/src/%.c
	@mkdir -p $(dir $@)
	$(CC) -std=c23 -O2 -w $(FULTA_VENDOR_DEF) $(FULTA_INCLUDES) -g -fsanitize=address,undefined -c $< -o $@

$(FULTA_LIB): $(FULTA_OBJS)
	@rm -f $@
	$(AR) rcs $@ $^

build/libjpeg/%.o: vendor/libjpeg-turbo/%.c
	@mkdir -p build/libjpeg
	$(CC) -std=gnu11 -O2 -w $(JPEG_INCLUDE) -g -fsanitize=address,undefined -c $< -o $@

build/libjpeg12/%.o: vendor/libjpeg-turbo/%.c
	@mkdir -p build/libjpeg12
	$(CC) -std=gnu11 -O2 -w -DBITS_IN_JSAMPLE=12 $(JPEG_INCLUDE) -g -fsanitize=address,undefined -c $< -o $@

build/libjpeg16/%.o: vendor/libjpeg-turbo/%.c
	@mkdir -p build/libjpeg16
	$(CC) -std=gnu11 -O2 -w -DBITS_IN_JSAMPLE=16 $(JPEG_INCLUDE) -g -fsanitize=address,undefined -c $< -o $@

build/libwebp/%.o: vendor/libwebp/%.c
	@mkdir -p $(dir $@)
	$(CC) -std=gnu11 -O2 -w $(WEBP_INCLUDE) -g -fsanitize=address,undefined -c $< -o $@

$(WEBP_LIB): $(WEBP_OBJS)
	@rm -f $@
	$(AR) rcs $@ $^

HOST_VENDOR_FLAGS = -g -fsanitize=address,undefined

build/dav1d/8/%.o: vendor/dav1d/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(DAV1D_FLAGS) -Ivendor/dav1d/config/host $(DAV1D_INCLUDE) -DBITDEPTH=8 $(HOST_VENDOR_FLAGS) -c $< -o $@

build/dav1d/16/%.o: vendor/dav1d/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(DAV1D_FLAGS) -Ivendor/dav1d/config/host $(DAV1D_INCLUDE) -DBITDEPTH=16 $(HOST_VENDOR_FLAGS) -c $< -o $@

build/dav1d/%.o: vendor/dav1d/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(DAV1D_FLAGS) -Ivendor/dav1d/config/host $(DAV1D_INCLUDE) $(HOST_VENDOR_FLAGS) -c $< -o $@

build/libavif/%.o: vendor/libavif/%.c
	@mkdir -p $(dir $@)
	$(CC) $(AVIF_FLAGS) $(HOST_VENDOR_FLAGS) -c $< -o $@

$(AVIF_LIB): $(AVIF_OBJS) $(DAV1D_OBJS)
	@rm -f $@
	$(AR) rcs $@ $^

# RV-162 (D-196): the core and the host PAL are compiled once into build/host/, each object with its header
# dependencies (-MMD -MP), and every test links them; a changed header rebuilds what includes it.
HOST_CFLAGS = $(CFLAGS) $(JPEG_INCLUDE) $(WEBP_INCLUDE) $(AVIF_INCLUDE) $(FULTA_MINIZ_DEF) -I$(FULTA)/vendor/miniz
HOST_OBJS = $(patsubst src/%.c,build/host/%.o,$(SRCS_CORE) $(SRCS_PAL_COMMON) $(SRCS_PAL_HOST))

build/host/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -MMD -MP -c $< -o $@

build/rvfb/%.o: src/fb/%.c
	@mkdir -p $(dir $@)
	$(CC) $(FB_CFLAGS) -MMD -MP -c $< -o $@

build/tests/test_rvfb.o: tests/test_rvfb.c
	@mkdir -p build/tests
	$(CC) $(FB_CFLAGS) -MMD -MP -c $< -o $@

build/tests/test_rvfb: build/tests/test_rvfb.o $(FB_OBJS) $(PROVEN_LIB)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -o $@

build/tests/%.o: tests/%.c
	@mkdir -p build/tests
	$(CC) $(HOST_CFLAGS) -MMD -MP -c $< -o $@

build/tests/%: build/tests/%.o $(HOST_OBJS) $(JPEG_OBJS) $(JPEG12_OBJS) $(JPEG16_OBJS) $(FULTA_LIB) $(PROVEN_LIB) $(WEBP_LIB) $(AVIF_LIB)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -o $@

.SECONDARY: $(TEST_BINS:=.o)
-include $(HOST_OBJS:.o=.d) $(TEST_BINS:=.d) $(FB_OBJS:.o=.d)

test: $(TEST_BINS)
	@echo "=== Running Rubraview Core Unit Tests ==="
	@for t in $(TEST_BINS); do \
		echo "Running $$t..."; \
		$$t || exit 1; \
	done
	@$(MAKE) --no-print-directory fuzz-smoke
	@echo "All tests passed successfully!"

# The tests of some areas only (tests/areas.mk): `make test-area AREA="media ui"`. A fast loop while working;
# `make test` (the gate's) still runs every test. scripts/test-changed.sh picks the areas from the changed files.
include tests/areas.mk
AREA_BINS = $(sort $(filter $(TEST_BINS),$(foreach a,$(AREA),$(patsubst %,build/tests/test_%,$(AREA_$(a)))) $(patsubst %,build/tests/test_%,$(TESTS))))

test-area: $(AREA_BINS)
	@test -n "$(AREA_BINS)" || { echo "test-area: no tests (AREA= one of $(TEST_AREAS), or TESTS=)"; exit 2; }
	@echo "=== Tests of $(or $(AREA),the named tests) ($(words $(AREA_BINS))) ==="
	@for t in $(AREA_BINS); do \
		echo "Running $$t..."; \
		$$t || exit 1; \
	done
	@echo "Area tests passed."

# RV-156: hostile input. The core built with coverage callbacks for our own
# fuzzer (tests/fuzz/driver.c, built without them); arena allocations are
# wrapped so the arena's unused bytes stay poisoned. `fuzz-smoke` is part of
# `test`: every target, a fixed seed, a short run. Long runs: scripts/fuzz.sh.
FUZZ_SEED ?= 1
FUZZ_RUNS ?= 1000
FUZZ_SECONDS ?= 1
FUZZ_REFUSALS ?= 20
build/fuzz/driver.o: tests/fuzz/driver.c tests/fuzz/fuzz.h
	@mkdir -p build/fuzz
	$(CC) $(CFLAGS) -c $< -o $@

build/fuzz/fuzz: tests/fuzz/targets.c $(SRCS_CORE) $(SRCS_PAL_COMMON) $(SRCS_PAL_HOST) build/fuzz/driver.o $(JPEG_OBJS) $(JPEG12_OBJS) $(JPEG16_OBJS) $(FULTA_LIB) $(PROVEN_LIB) $(WEBP_LIB) $(AVIF_LIB)
	@mkdir -p build/fuzz
	$(CC) $(CFLAGS) -fsanitize-coverage=trace-pc $(JPEG_INCLUDE) $(WEBP_INCLUDE) $(AVIF_INCLUDE) $(FULTA_MINIZ_DEF) -I$(FULTA)/vendor/miniz $^ \
		-Wl,--wrap=proven_arena_alloc_aligned -Wl,--wrap=proven_arena_realloc_aligned \
		-Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc $(LDFLAGS) -o $@

fuzz-smoke: build/fuzz/fuzz
	@echo "=== Hostile input (fuzz-smoke: seed $(FUZZ_SEED), $(FUZZ_RUNS) runs or $(FUZZ_SECONDS) s a target) ==="
	@build/fuzz/fuzz all --seed $(FUZZ_SEED) --runs $(FUZZ_RUNS) --seconds $(FUZZ_SECONDS)
	@echo "=== Memory that runs out (every seed, its requests refused in turn at up to $(FUZZ_REFUSALS) places) ==="
	@build/fuzz/fuzz all --no-memory $(FUZZ_REFUSALS)

check:
	@sh scripts/project-check.sh
	@sh scripts/context-budget.sh

# The UCRT toolchain (owner, 2026-11-08: "ucrt 의존 빌드가 더 바람직해 보이는데"): the executable links the
# Universal C Runtime that Windows 10/11 carry (Windows 7 SP1 with KB2999226), not the old msvcrt.
MINGW_PREFIX ?= x86_64-w64-mingw32ucrt-
MINGW_CC ?= $(MINGW_PREFIX)gcc

MINGW_AR ?= $(MINGW_PREFIX)ar

build/fulta-win/vendor/bzip2_alz/%.o: $(FULTA)/vendor/bzip2_alz/%.c
	@mkdir -p $(dir $@)
	$(MINGW_CC) -std=c11 -O2 -w $(FULTA_VENDOR_DEF) -include $(FULTA)/vendor/bzip2_alz/alz_bzip2_rename.h -I$(FULTA)/vendor/bzip2_alz -c $< -o $@

build/fulta-win/vendor/%.o: $(FULTA)/vendor/%.c
	@mkdir -p $(dir $@)
	$(MINGW_CC) -std=c11 -O2 -w $(FULTA_VENDOR_DEF) $(FULTA_INCLUDES) -c $< -o $@

build/fulta-win/src/lha/lhadec/src/%.o: $(FULTA)/src/lha/lhadec/src/%.c
	@mkdir -p $(dir $@)
	$(MINGW_CC) -std=c23 -O2 -w $(FULTA_VENDOR_DEF) -include $(FULTA)/src/lha/lhadec_shim.h $(FULTA_INCLUDES) -c $< -o $@

build/fulta-win/src/%.o: $(FULTA)/src/%.c
	@mkdir -p $(dir $@)
	$(MINGW_CC) -std=c23 -O2 -w $(FULTA_VENDOR_DEF) $(FULTA_INCLUDES) -c $< -o $@

$(FULTA_LIB_WIN): $(FULTA_OBJS_WIN)
	@rm -f $@
	$(MINGW_AR) rcs $@ $^

build/proven-win/%.o: vendor/proven/%.c
	@mkdir -p $(dir $@)
	$(MINGW_CC) -std=c23 -O2 -w $(PROVEN_INCLUDES) -c $< -o $@

$(PROVEN_LIB_WIN): $(PROVEN_OBJS_WIN)
	@rm -f $@
	$(MINGW_AR) rcs $@ $^

build/libjpeg-win/%.o: vendor/libjpeg-turbo/%.c
	@mkdir -p build/libjpeg-win
	$(MINGW_CC) -std=gnu11 -O2 -w $(JPEG_INCLUDE) -c $< -o $@

build/libjpeg12-win/%.o: vendor/libjpeg-turbo/%.c
	@mkdir -p build/libjpeg12-win
	$(MINGW_CC) -std=gnu11 -O2 -w -DBITS_IN_JSAMPLE=12 $(JPEG_INCLUDE) -c $< -o $@

build/libjpeg16-win/%.o: vendor/libjpeg-turbo/%.c
	@mkdir -p build/libjpeg16-win
	$(MINGW_CC) -std=gnu11 -O2 -w -DBITS_IN_JSAMPLE=16 $(JPEG_INCLUDE) -c $< -o $@

build/libwebp-win/%.o: vendor/libwebp/%.c
	@mkdir -p $(dir $@)
	$(MINGW_CC) -std=gnu11 -O2 -w $(WEBP_INCLUDE) -c $< -o $@

$(WEBP_LIB_WIN): $(WEBP_OBJS_WIN)
	@rm -f $@
	$(MINGW_AR) rcs $@ $^

build/dav1d-win/8/%.o: vendor/dav1d/src/%.c
	@mkdir -p $(dir $@)
	$(MINGW_CC) $(DAV1D_FLAGS) -Ivendor/dav1d/config/win $(DAV1D_INCLUDE) -DBITDEPTH=8 -c $< -o $@

build/dav1d-win/16/%.o: vendor/dav1d/src/%.c
	@mkdir -p $(dir $@)
	$(MINGW_CC) $(DAV1D_FLAGS) -Ivendor/dav1d/config/win $(DAV1D_INCLUDE) -DBITDEPTH=16 -c $< -o $@

build/dav1d-win/%.o: vendor/dav1d/src/%.c
	@mkdir -p $(dir $@)
	$(MINGW_CC) $(DAV1D_FLAGS) -Ivendor/dav1d/config/win $(DAV1D_INCLUDE) -c $< -o $@

build/libavif-win/%.o: vendor/libavif/%.c
	@mkdir -p $(dir $@)
	$(MINGW_CC) $(AVIF_FLAGS) -c $< -o $@

$(AVIF_LIB_WIN): $(AVIF_OBJS_WIN) $(DAV1D_OBJS_WIN)
	@rm -f $@
	$(MINGW_AR) rcs $@ $^

# The icon and the version Explorer shows (owner, 2026-09-29).
MINGW_WINDRES ?= $(MINGW_PREFIX)windres
RES_WIN = build/rubraview-res.o
$(RES_WIN): src/app/rubraview.rc resources/distribution/rubraview.ico $(wildcard resources/distribution/rubraview-*.ico) include/rubraview/version.h
	@mkdir -p build
	$(MINGW_WINDRES) -I include -I . -O coff $< -o $@

# D-86: the COM server of Rubraview's item in Windows 11's context menu. It
# sits beside rubraview.exe; scripts/package.sh makes the package that names it.
# D-276: its memory, text and formatting through proven_c_lib, as the viewer's.
MENU_DLL = dist/rubraview_menu.dll
$(MENU_DLL): src/menu/rubraview_menu.c src/menu/rubraview_menu.def include/rubraview/pal/pal_wide.h include/rubraview/core.h $(PROVEN_LIB_WIN)
	@mkdir -p dist
	$(MINGW_CC) -std=c23 -O2 -Wall -Wextra -Werror -shared -s \
		-Iinclude $(PROVEN_API) \
		src/menu/rubraview_menu.c src/menu/rubraview_menu.def \
		$(PROVEN_LIB_WIN) -lole32 -lshlwapi -ladvapi32 -luser32 -luuid -o $@

# RV-339, RV-354 (R391, D-427): Explorer's thumbnails. The DLL Windows asks decodes nothing; the EXE makes one thumbnail and ends.
THUMBS_DLL = dist/rubraview_thumbs.dll
THUMBS_EXE = dist/rubraview_thumbs.exe
THUMBS_FLAGS = -std=c23 -O2 -Wall -Wextra -Werror -static -s -ffunction-sections -fdata-sections -Wl,--gc-sections -Iinclude -Isrc/thumbs \
               -Ivendor/fultaarc/include $(PROVEN_API)
SRCS_THUMBS = src/thumbs/rubraview_thumbs_worker.c src/core/xthumb.c src/core/qoi.c src/core/avif_read.c src/core/exif.c src/core/glob.c \
              src/core/path.c src/core/sort.c src/core/memory.c src/core/utf8.c
$(THUMBS_DLL): src/thumbs/rubraview_thumbs.c src/thumbs/rubraview_thumbs.def src/thumbs/thumbs_wire.h include/rubraview/xthumb.h include/rubraview/core.h $(PROVEN_LIB_WIN)
	@mkdir -p dist
	$(MINGW_CC) $(THUMBS_FLAGS) -shared src/thumbs/rubraview_thumbs.c src/thumbs/rubraview_thumbs.def $(PROVEN_LIB_WIN) \
		-lole32 -lgdi32 -ladvapi32 -luuid -o $@
	@! $(MINGW_PREFIX)objdump -p $@ | grep -qi 'DLL Name: lib' || { echo "win64: $@ imports a lib*.dll"; exit 1; }
$(THUMBS_EXE): $(SRCS_THUMBS) src/thumbs/thumbs_wire.h include/rubraview/xthumb.h include/rubraview/core.h $(FULTA_LIB_WIN) $(PROVEN_LIB_WIN) $(AVIF_LIB_WIN)
	@mkdir -p dist
	$(MINGW_CC) $(THUMBS_FLAGS) -municode -mwindows $(AVIF_INCLUDE) $(SRCS_THUMBS) $(FULTA_LIB_WIN) $(AVIF_LIB_WIN) $(PROVEN_LIB_WIN) \
		-lbcrypt -lole32 -lwindowscodecs -luuid -o $@
	@! $(MINGW_PREFIX)objdump -p $@ | grep -qi 'DLL Name: lib' || { echo "win64: $@ imports a lib*.dll"; exit 1; }

# RV-339, T604: asks Windows' thumbnail cache for a file's thumbnail, as Explorer does (tests/win/thumb_probe.c).
THUMB_PROBE = build/thumb_probe.exe
$(THUMB_PROBE): tests/win/thumb_probe.c
	@mkdir -p build
	$(MINGW_CC) -std=c23 -O2 -Wall -Wextra -Werror -municode $< -lole32 -lshell32 -lshlwapi -lgdi32 -luuid -o $@
thumb-probe: $(THUMB_PROBE)

# D-276, T352: drives the menu DLL as Explorer does, on the VM (tests/win/menu_probe.c says how).
MENU_PROBE = build/menu_probe.exe
$(MENU_PROBE): tests/win/menu_probe.c
	@mkdir -p build
	$(MINGW_CC) -std=c23 -O2 -Wall -Wextra -Werror -municode tests/win/menu_probe.c -lole32 -lshell32 -ladvapi32 -luuid -o $@
menu-probe: $(MENU_PROBE)

# RV-223, T354: when a drop target asks a drag source or the clipboard for files (tests/win/dragout_probe.c).
DRAGOUT_PROBE = build/dragout_probe.exe
$(DRAGOUT_PROBE): tests/win/dragout_probe.c
	@mkdir -p build
	$(MINGW_CC) -std=c23 -O2 -Wall -Wextra -Werror -municode -mwindows tests/win/dragout_probe.c -lole32 -lshell32 -luuid -o $@
dragout-probe: $(DRAGOUT_PROBE)

win64: $(FULTA_LIB_WIN) $(PROVEN_LIB_WIN) $(WEBP_LIB_WIN) $(AVIF_LIB_WIN) $(JPEG_OBJS_WIN) $(JPEG12_OBJS_WIN) $(JPEG16_OBJS_WIN) $(RES_WIN) $(MENU_DLL) $(THUMBS_DLL) $(THUMBS_EXE)
	@echo "Cross-building Windows x86_64 target"
	@mkdir -p dist
	$(MINGW_CC) -std=c23 -O2 -Wall -Wextra -Werror -municode -mwindows \
		$(JPEG_INCLUDE) $(WEBP_INCLUDE) $(AVIF_INCLUDE) \
		-Iinclude -Iinclude/rvfb -Ivendor/fultaarc/include $(PROVEN_API) -Ivendor/rubrapack $(FFMPEG_INCLUDE) \
		$(SRCS_CORE) $(SRCS_FB) $(SRCS_PAL_COMMON) $(SRCS_PAL_WIN32) $(SRCS_APP) $(JPEG_OBJS_WIN) $(JPEG12_OBJS_WIN) $(JPEG16_OBJS_WIN) $(RES_WIN) \
		$(FULTA_LIB_WIN) $(PROVEN_LIB_WIN) $(WEBP_LIB_WIN) $(AVIF_LIB_WIN) -lbcrypt \
		-ld2d1 -ld3d11 -ldxgi -ldwrite -lole32 -loleaut32 -luuid -lwindowscodecs -lshcore -ldwmapi -lshell32 -lgdi32 -lmfuuid -limm32 -lcomdlg32 -lwinspool -lruntimeobject -lshlwapi -lpropsys -lwintrust -lcrypt32 -lcryptui -lauthz -lwinhttp -lnetapi32 -lmpr \
		-static \
		-o dist/$(EXE_NAME)
	@echo "Linked: dist/$(EXE_NAME)"
	@# No DLL beside it (D-90): a toolchain whose threads are winpthread must not make one needed.
	@! $(MINGW_PREFIX)objdump -p dist/$(EXE_NAME) | grep -qi 'DLL Name: lib' || { echo "win64: dist/$(EXE_NAME) imports a lib*.dll"; exit 1; }

# A diagnostic, not part of the viewer: it asks a Windows machine which
# media formats it can decode by itself. That question cannot be answered
# from this build machine, and the answer decides how much of §5.1 needs
# FFmpeg at all.
# RV-390: rvfb's tests for a run on Windows (its default backend is used by other programs there), from a folder that
# has build/tests in it.
rvfb-win: $(PROVEN_LIB_WIN)
	@mkdir -p dist
	$(MINGW_CC) -std=c23 -O1 -Wall -Wextra -Werror -Iinclude/rvfb $(PROVEN_API) tests/test_rvfb.c $(SRCS_FB) $(PROVEN_LIB_WIN) \
		-o dist/test_rvfb.exe -static -lole32 -lshell32 -luuid -ladvapi32 -lbcrypt -lws2_32

mfprobe:
	@mkdir -p dist
	$(MINGW_CC) -std=c11 -O2 -Wall -Wextra -municode tools/mfprobe.c \
		-o dist/$(PROBE_NAME) -lmfplat -lmfreadwrite -lmfuuid -lole32 -loleaut32
	@echo "Built: dist/$(PROBE_NAME) — run it on Windows, optionally with a file to test"

# RV-083: the release layout, under dist/ with everything else a build
# produces. Depends on win64 rather than repeating it, so what is packaged
# is always what was just built. (The codec probe is a developer's tool
# now, `make mfprobe`, and is not packaged.)
package: win64
	@sh scripts/package.sh $(VERSION)

# D-122: the Microsoft Store's package, from the folder `make package` made.
store:
	@sh scripts/package-store.sh $(VERSION)


clean:
	rm -rf build/ dist/
