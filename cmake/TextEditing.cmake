# Pinned Unicode segmentation; no dependency on editor, rendering or a window.
include(FetchContent)
enable_language(C)
FetchContent_Declare(sentwin_utf8proc
    URL https://codeload.github.com/JuliaStrings/utf8proc/tar.gz/refs/tags/v2.11.0
    URL_HASH SHA256=c24379b5fa0a429a1f9a3fc23b44a75f2b141a34c09146a529a55d20a5808070
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR sentwin-no-upstream-project)
FetchContent_MakeAvailable(sentwin_utf8proc)
# Build only the library, not upstream install rules/tests. License remains in
# the pinned source distribution (MIT code, Unicode data license).
add_library(SenTwinUnicode STATIC EXCLUDE_FROM_ALL
    "${sentwin_utf8proc_SOURCE_DIR}/utf8proc.c"
    "${CMAKE_SOURCE_DIR}/src/runtime/ui/UnicodeText.cpp")
target_include_directories(SenTwinUnicode PRIVATE "${sentwin_utf8proc_SOURCE_DIR}")
target_include_directories(SenTwinUnicode PUBLIC "${CMAKE_SOURCE_DIR}/src")
target_compile_features(SenTwinUnicode PUBLIC cxx_std_20)
target_compile_definitions(SenTwinUnicode PRIVATE UTF8PROC_STATIC)
add_library(SenTwinTextEditing STATIC EXCLUDE_FROM_ALL
    "${CMAKE_SOURCE_DIR}/src/runtime/ui/TextEditModel.cpp")
target_include_directories(SenTwinTextEditing PUBLIC "${CMAKE_SOURCE_DIR}/src")
target_compile_features(SenTwinTextEditing PUBLIC cxx_std_20)
target_link_libraries(SenTwinTextEditing PRIVATE SenTwinUnicode)
