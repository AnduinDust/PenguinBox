cmake_minimum_required(VERSION 3.20)
project(PenguinBox VERSION 1.4.0 LANGUAGES C CXX)

# 仅构建 x64 原生版本，并全局使用静态 MSVC 运行库 (/MT) 实现真正零依赖单文件 EXE
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(MSVC)
    add_compile_options(/utf-8 /MP)
    # Release 开启全程序优化与死代码剥离，极致压缩单文件体积
    add_compile_options($<$<CONFIG:Release>:/O2> $<$<CONFIG:Release>:/GL>)
    add_link_options($<$<CONFIG:Release>:/LTCG> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
endif()

# ==================== 1. 静态库：miniz (MIT, ZIP64) ====================
add_library(miniz_static STATIC
    third_party/miniz/miniz.c
    third_party/miniz/miniz.h
)
target_include_directories(miniz_static PUBLIC third_party/miniz)
target_compile_definitions(miniz_static PRIVATE _CRT_SECURE_NO_WARNINGS)

# ==================== 2. 静态库：libwebp 解码子集 (BSD-3, x64 SSE2/SSE4.1) ====================
set(WEBP_DEC_SOURCES
    third_party/libwebp/src/dec/alpha_dec.c
    third_party/libwebp/src/dec/buffer_dec.c
    third_party/libwebp/src/dec/frame_dec.c
    third_party/libwebp/src/dec/idec_dec.c
    third_party/libwebp/src/dec/io_dec.c
    third_party/libwebp/src/dec/quant_dec.c
    third_party/libwebp/src/dec/tree_dec.c
    third_party/libwebp/src/dec/vp8_dec.c
    third_party/libwebp/src/dec/vp8l_dec.c
    third_party/libwebp/src/dec/webp_dec.c

    third_party/libwebp/src/dsp/alpha_processing.c
    third_party/libwebp/src/dsp/alpha_processing_sse2.c
    third_party/libwebp/src/dsp/alpha_processing_sse41.c
    third_party/libwebp/src/dsp/cpu.c
    third_party/libwebp/src/dsp/dec.c
    third_party/libwebp/src/dsp/dec_clip_tables.c
    third_party/libwebp/src/dsp/dec_sse2.c
    third_party/libwebp/src/dsp/dec_sse41.c
    third_party/libwebp/src/dsp/filters.c
    third_party/libwebp/src/dsp/filters_sse2.c
    third_party/libwebp/src/dsp/lossless.c
    third_party/libwebp/src/dsp/lossless_sse2.c
    third_party/libwebp/src/dsp/lossless_sse41.c
    third_party/libwebp/src/dsp/rescaler.c
    third_party/libwebp/src/dsp/rescaler_sse2.c
    third_party/libwebp/src/dsp/upsampling.c
    third_party/libwebp/src/dsp/upsampling_sse2.c
    third_party/libwebp/src/dsp/upsampling_sse41.c
    third_party/libwebp/src/dsp/yuv.c
    third_party/libwebp/src/dsp/yuv_sse2.c
    third_party/libwebp/src/dsp/yuv_sse41.c

    third_party/libwebp/src/utils/bit_reader_utils.c
    third_party/libwebp/src/utils/color_cache_utils.c
    third_party/libwebp/src/utils/filters_utils.c
    third_party/libwebp/src/utils/huffman_utils.c
    third_party/libwebp/src/utils/palette.c
    third_party/libwebp/src/utils/quant_levels_dec_utils.c
    third_party/libwebp/src/utils/random_utils.c
    third_party/libwebp/src/utils/rescaler_utils.c
    third_party/libwebp/src/utils/thread_utils.c
    third_party/libwebp/src/utils/utils.c
)
add_library(webpdecoder_static STATIC ${WEBP_DEC_SOURCES})
target_include_directories(webpdecoder_static PUBLIC
    third_party/libwebp
    third_party/libwebp/src
)
target_compile_definitions(webpdecoder_static PRIVATE _CRT_SECURE_NO_WARNINGS)

# ==================== 3. 原生便携解压向导：PenguinBox.SetupWizard.exe (x64 /MT) ====================
add_executable(PenguinBox.SetupWizard WIN32
    src/setup_wizard/main.cpp
    src/setup_wizard/resources.rc
)
target_include_directories(PenguinBox.SetupWizard PRIVATE
    src
    third_party
)
target_compile_definitions(PenguinBox.SetupWizard PRIVATE UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(PenguinBox.SetupWizard PRIVATE
    miniz_static
    comctl32
    ole32
    shell32
    uuid
)
if(MSVC)
    target_compile_options(PenguinBox.SetupWizard PRIVATE /W4 /wd4100 /wd4244 /wd4267)
    target_link_options(PenguinBox.SetupWizard PRIVATE /MANIFEST:NO)
endif()

# 编译完成后复制 SetupWizard 到固定嵌入目录，避免 rc.exe 处理宏引号与路径转义问题
add_custom_command(TARGET PenguinBox.SetupWizard POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/embedded"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:PenguinBox.SetupWizard>"
        "${CMAKE_BINARY_DIR}/embedded/PenguinBox.SetupWizard.exe"
)

# ==================== 4. 主程序本体：PenguinBox.exe (x64 /MT 真正单文件) ====================
add_executable(PenguinBox WIN32
    src/app/main.cpp
    src/app/BuiltinI18n.cpp
    src/app/IconService.cpp
    src/app/HardwareInfo.cpp
    src/app/D2DHelpers.cpp
    src/app/MainWindow.cpp
    src/app/MainWindowModals.cpp
    src/app/resources.rc
)
# 确保先编好 SetupWizard，再将其直接嵌入 PenguinBox.exe 的 RCDATA 资源中
add_dependencies(PenguinBox PenguinBox.SetupWizard)

target_include_directories(PenguinBox PRIVATE
    src
    src/app
    third_party
    "${CMAKE_BINARY_DIR}/embedded"
)
target_compile_definitions(PenguinBox PRIVATE
    UNICODE
    _UNICODE
    _CRT_SECURE_NO_WARNINGS
)
target_link_libraries(PenguinBox PRIVATE
    miniz_static
    webpdecoder_static
    d2d1
    dwrite
    dwmapi
    windowscodecs
    wbemuuid
    ole32
    oleaut32
    shell32
    shlwapi
    comctl32
    bcrypt
    iphlpapi
    ws2_32
    uuid
)
if(MSVC)
    target_compile_options(PenguinBox PRIVATE /W4 /wd4100 /wd4244 /wd4267)
    target_link_options(PenguinBox PRIVATE /MANIFEST:NO)
endif()
