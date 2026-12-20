# Lynx Voice Input (1.13.0): let the engine read picked model files through their descriptor (see lynx_fd_files.c).
# Included after add_subdirectory(transcribe.cpp) - by the app and by tools/lynx-tests/native/fdload.
# transcribe (model loaders), ggml-base (gguf_init_from_file -> fopen) and ggml open model files. ggml matters too:
# on Android it carries the statically linked libc++ whose std::ifstream / std::filesystem code the other libraries
# use (std::basic_filebuf::open -> fopen, filesystem::status -> stat). Each library gets its own hidden copy.
set(LYNX_FD_FILES_SRC ${CMAKE_CURRENT_LIST_DIR}/lynx_fd_files.c)
foreach(lynx_fd_target transcribe ggml-base ggml)
    if(NOT TARGET ${lynx_fd_target})
        message(FATAL_ERROR "lynx_fd_files: target ${lynx_fd_target} not found (transcribe.cpp layout changed?)")
    endif()
    get_target_property(lynx_fd_type ${lynx_fd_target} TYPE)
    if(NOT lynx_fd_type STREQUAL "SHARED_LIBRARY")
        # --wrap is a link step option: a static archive would silently keep the plain fopen()
        message(FATAL_ERROR "lynx_fd_files: ${lynx_fd_target} is ${lynx_fd_type}, expected SHARED_LIBRARY (SKBUILD/TRANSCRIBE_BUILD_SHARED)")
    endif()
    target_sources(${lynx_fd_target} PRIVATE ${LYNX_FD_FILES_SRC})
    target_link_options(${lynx_fd_target} PRIVATE "LINKER:--wrap=fopen" "LINKER:--wrap=stat")
endforeach()
