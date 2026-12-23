#include "video.h"
#include <psp2/kernel/sysmem.h>
#include <psp2/videodec.h>
#include <stdlib.h>
#include <string.h>

static SceAvcdecCtrl decoder;
static SceUID memblock = -1;
static int ready;

static void release_memory(void) { if (memblock >= 0) sceKernelFreeMemBlock(memblock); memblock = -1; }

/* A real console wants this memory physically contiguous or aligned to 1 MB (Vita3K accepts anything). */
static int create_decoder(const SceAvcdecQueryDecoderInfo *query, SceSize size, int contiguous) {
    SceKernelAllocMemBlockOpt opt;
    memset(&opt, 0, sizeof opt);
    opt.size = sizeof opt; opt.attr = SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_ALIGNMENT; opt.alignment = 1 << 20;
    memblock = contiguous ? sceKernelAllocMemBlock("dgr_decoder", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, size, NULL)
                          : sceKernelAllocMemBlock("dgr_decoder", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, size, &opt);
    if (memblock < 0) return memblock;
    memset(&decoder, 0, sizeof decoder);
    decoder.frameBuf.size = size;
    int err = sceKernelGetMemBlockBase(memblock, &decoder.frameBuf.pBuf);
    if (err >= 0) err = sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &decoder, query);
    if (err < 0) release_memory();
    return err;
}

/* The Mac's low latency encoder keeps 9 long-term pictures plus the last one (max_num_ref_frames 10 in its SPS).
   With fewer places the console decodes about four pictures, then answers SCE_AVCDEC_ERROR_OUT_OF_MEMORY until the next keyframe. */
static int open_decoder(unsigned references) {
    SceVideodecQueryInitInfoHwAvcdec init;
    memset(&init, 0, sizeof init);
    init.size = sizeof init; init.horizontal = DGR_W; init.vertical = DGR_H; init.numOfRefFrames = references; init.numOfStreams = 1;
    int err = sceVideodecInitLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC, &init);
    dgr_log("video: %u references, library 0x%08x", references, (unsigned)err);
    if (err < 0) return err;
    SceAvcdecQueryDecoderInfo query; SceAvcdecDecoderInfo info;
    memset(&query, 0, sizeof query); memset(&info, 0, sizeof info);
    query.horizontal = DGR_W; query.vertical = DGR_H; query.numOfRefFrames = references;
    err = sceAvcdecQueryDecoderMemSize(SCE_VIDEODEC_TYPE_HW_AVCDEC, &query, &info);
    dgr_log("video: memory size 0x%08x, needs %u bytes", (unsigned)err, (unsigned)info.frameMemSize);
    if (err >= 0) {
        SceSize size = (info.frameMemSize + 0xFFFFF) & ~0xFFFFF;
        for (int contiguous = 1; contiguous >= 0; contiguous--) {
            err = create_decoder(&query, size, contiguous);
            dgr_log("video: decoder in %s memory 0x%08x", contiguous ? "contiguous" : "graphics", (unsigned)err);
            if (err >= 0) { ready = 1; return 0; }
        }
    }
    sceVideodecTermLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC);
    return err;
}

int video_init(void) {
    int err = open_decoder(10);
    return err < 0 ? open_decoder(3) : err; /* as before: a stuttering picture is better than none */
}

int video_decode(const uint8_t *data, size_t len, vita2d_texture *target) {
    if (!ready) return -1;
    SceAvcdecAu au; SceAvcdecArrayPicture array; SceAvcdecPicture picture, *list[1] = {&picture};
    memset(&au, 0, sizeof au); memset(&array, 0, sizeof array); memset(&picture, 0, sizeof picture);
    au.es.pBuf = (void *)data; au.es.size = len;
    au.dts.lower = au.dts.upper = au.pts.lower = au.pts.upper = 0xFFFFFFFF;
    array.numOfElm = 1; array.pPicture = list;
    picture.size = sizeof picture;
    /* Y, U and V planes one after the other: the GPU converts them to colour when drawing. */
    picture.frame.pixelType = SCE_AVCDEC_PIXELFORMAT_YUV420_RASTER;
    picture.frame.framePitch = DGR_W; /* vita2d cannot report the stride of a YUV texture: checked at creation */
    picture.frame.frameWidth = DGR_W; picture.frame.frameHeight = DGR_H;
    picture.frame.pPicture[0] = vita2d_texture_get_datap(target);
    int err = sceAvcdecDecode(&decoder, &au, &array);
    if (err < 0) return err;
    return array.numOfOutput > 0;
}

vita2d_texture *video_create_texture(void) {
    /* One byte per pixel and 1.5 rows per row: room for the three YUV420 planes. */
    vita2d_texture *t = vita2d_create_empty_texture_format(DGR_W, DGR_H * 3 / 2, SCE_GXM_TEXTURE_FORMAT_U8_R111);
    if (!t) return NULL;
    if (vita2d_texture_get_stride(t) != DGR_W ||
        sceGxmTextureInitLinear(&t->gxm_tex, vita2d_texture_get_datap(t), SCE_GXM_TEXTURE_FORMAT_YUV420P3_CSC1, DGR_W, DGR_H, 0) < 0) {
        vita2d_free_texture(t);
        return NULL;
    }
    return t;
}

void video_fini(void) {
    if (!ready) return;
    sceAvcdecDeleteDecoder(&decoder);
    release_memory();
    sceVideodecTermLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC);
    ready = 0;
}
