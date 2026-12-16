#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>

#include <stdio.h>

int main(void) {
  const AVCodec *decoder = avcodec_find_decoder_by_name("h264");
  if (!decoder) {
    fputs("TMOS FFmpeg is missing its built-in H.264 decoder\n", stderr);
    return 1;
  }
  for (int index = 0;; ++index) {
    const AVCodecHWConfig *config = avcodec_get_hw_config(decoder, index);
    if (!config)
      break;
    if (config->device_type == AV_HWDEVICE_TYPE_VAAPI &&
        config->pix_fmt == AV_PIX_FMT_VAAPI &&
        (config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX)) {
      puts("TMOS FFmpeg built-in H.264 decoder exposes VA-API device output.");
      return 0;
    }
  }
  fputs("TMOS FFmpeg H.264 decoder has no VA-API hardware-device path\n",
        stderr);
  return 1;
}
