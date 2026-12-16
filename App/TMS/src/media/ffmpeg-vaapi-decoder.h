#ifndef TMS_FFMPEG_VAAPI_DECODER_H
#define TMS_FFMPEG_VAAPI_DECODER_H

#include <libavutil/buffer.h>
#include <libavutil/frame.h>

#include <stddef.h>
#include <stdint.h>

struct tms_ffmpeg_vaapi_decoder;
typedef int (*tms_ffmpeg_decoded_frame_fn)(void *context,
                                           const AVFrame *frame);

/* Opens TMOS FFmpeg's H.264 decoder with VA-API output on the selected GPU
 * render node. Frames are borrowed by the callback until it returns. */
struct tms_ffmpeg_vaapi_decoder *tms_ffmpeg_vaapi_decoder_open(
    const char *render_node, char *error, size_t error_size);
AVBufferRef *tms_ffmpeg_vaapi_decoder_device(
    const struct tms_ffmpeg_vaapi_decoder *decoder);
int tms_ffmpeg_vaapi_decoder_packet(
    struct tms_ffmpeg_vaapi_decoder *decoder, const uint8_t *data,
    size_t size, int64_t pts, tms_ffmpeg_decoded_frame_fn callback,
    void *context, char *error, size_t error_size);
int tms_ffmpeg_vaapi_decoder_flush(
    struct tms_ffmpeg_vaapi_decoder *decoder,
    tms_ffmpeg_decoded_frame_fn callback, void *context, char *error,
    size_t error_size);
void tms_ffmpeg_vaapi_decoder_close(
    struct tms_ffmpeg_vaapi_decoder *decoder);

#endif
