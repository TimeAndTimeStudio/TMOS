# GCC 16 reports an array-bounds false positive while inlining libstdc++'s
# std::map initializer-list constructor in Intel's HEVC DDI translation unit.
# Keep the warning enabled, but do not promote this one upstream/toolchain
# diagnostic to an error. Other translation units retain -Werror.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  set(tmos_hevc_ddi "${TMOS_INTEL_MEDIA_SOURCE}/media_driver/linux/common/codec/ddi/media_ddi_encode_hevc.cpp")
  if(EXISTS "${tmos_hevc_ddi}")
    set_source_files_properties("${tmos_hevc_ddi}"
      PROPERTIES COMPILE_OPTIONS "-Wno-error=array-bounds")
  endif()
endif()
