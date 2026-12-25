# The Windows document_container. Builds alone (cmake --preset x64-release) with YurbaHTML next to it or downloaded.
cmake_minimum_required(VERSION 3.28)
project(YurbaHTML-Render LANGUAGES C CXX)
if(NOT COMMAND yurba_require)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../YurbaHTML/cmake/YurbaCommon.cmake)
        include(${CMAKE_CURRENT_SOURCE_DIR}/../YurbaHTML/cmake/YurbaCommon.cmake)
    else()
        set(YURBA_GIT_BASE https://github.com/Yurba-Studio CACHE STRING "Where the Yurba projects not in YURBA_WORKSPACE are downloaded from")
        set(YURBA_GIT_TAG main CACHE STRING "The branch or tag of a downloaded Yurba project whose yurba_require names no TAG")
        include(FetchContent)
        FetchContent_Declare(YurbaHTML GIT_REPOSITORY ${YURBA_GIT_BASE}/yurba-html.git GIT_TAG ${YURBA_GIT_TAG}
            GIT_SHALLOW TRUE SOURCE_SUBDIR _none)
        FetchContent_MakeAvailable(YurbaHTML)
        include(${yurbahtml_SOURCE_DIR}/cmake/YurbaCommon.cmake)
    endif()
endif()
yurba_require(YurbaHTML)
yurba_require(YurbaDisplay)

add_library(yurba-html-render STATIC
    src/container.cpp
    src/offscreen_container.cpp
    src/system_settings.cpp
    src/canvas/canvas.cpp
    src/canvas/canvas_paint.cpp
    src/canvas/canvas_path.cpp
    src/canvas/canvas_pixels.cpp
    src/canvas/canvas_set.cpp
    src/canvas/canvas_text.cpp
    src/images/image.cpp
    src/images/image_cache.cpp
    src/images/image_decoder.cpp
    src/images/svg_image.cpp
    src/images/svg_page.cpp
    src/layers/bitmap_pool.cpp
    src/layers/cached_layers.cpp
    src/layers/clip_stack.cpp
    src/layers/filter_cache.cpp
    src/layers/filters.cpp
    src/layers/layer_stack.cpp
    src/paint/background.cpp
    src/paint/borders.cpp
    src/paint/box_shadow.cpp
    src/paint/draw_context.cpp
    src/paint/geometry.cpp
    src/paint/images.cpp
    src/paint/path_builder.cpp
    src/paint/text.cpp
    src/print/print.cpp
    src/print/printer.cpp
    src/text/font.cpp
    src/text/font_context.cpp
    src/text/font_drawing.cpp
    src/text/font_families.cpp
    src/text/font_instance_cache.cpp
    src/text/font_shaping.cpp
    src/text/memory_loader.cpp
    src/text/page_fonts.cpp
    src/text/web_fonts.cpp
    src/tiles/raster_worker.cpp
    src/tiles/tile_schedule.cpp
    src/tiles/tiles.cpp
)
target_include_directories(yurba-html-render PUBLIC include)
target_compile_definitions(yurba-html-render PRIVATE
    _WIN32_WINNT=0x0A00 WINVER=0x0A00 _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE _WINSOCK_DEPRECATED_NO_WARNINGS
    NOMINMAX _USE_MATH_DEFINES)
target_compile_options(yurba-html-render PRIVATE /wd4996)
target_link_libraries(yurba-html-render PUBLIC yurba-html yurba-display-draw yurba-display-image PRIVATE yurba-svg-draw)
yurba_standard(yurba-html-render 23)

yurba_export(yurba-html-render)
