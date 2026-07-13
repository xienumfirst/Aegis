cmake_minimum_required(VERSION 3.16)

# libsodium does not ship an upstream CMake project. Keep its released source
# tree intact and mirror the source-discovery approach used by upstream's
# build.zig so updates do not require maintaining a long hand-written list.
file(GLOB_RECURSE LIBSODIUM_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c"
)

add_library(libsodium STATIC ${LIBSODIUM_SOURCES})

target_include_directories(libsodium
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src/include"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/include/sodium"
)

target_compile_definitions(libsodium
    PUBLIC
        SODIUM_STATIC=1
    PRIVATE
        CONFIGURED=1
        HAVE_ATOMIC_OPS=1
        HAVE_C11_MEMORY_FENCES=1
        HAVE_GCC_MEMORY_FENCES=1
        HAVE_INLINE_ASM=1
        HAVE_INTTYPES_H=1
        HAVE_STDINT_H=1
        HAVE_TI_MODE=1
        NATIVE_LITTLE_ENDIAN=1
)

if(WIN32)
    target_compile_definitions(libsodium PRIVATE
        HAVE_RAISE=1
        HAVE_SYS_PARAM_H=1
    )
    if(MINGW)
        target_compile_definitions(libsodium PRIVATE TLS=_Thread_local)
    endif()
    target_link_libraries(libsodium PUBLIC advapi32)
endif()

if(CMAKE_SIZEOF_VOID_P EQUAL 8 AND
   CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64)$")
    target_compile_definitions(libsodium PRIVATE
        HAVE_CPUID=1
        HAVE_MMINTRIN_H=1
        HAVE_EMMINTRIN_H=1
        HAVE_PMMINTRIN_H=1
        HAVE_TMMINTRIN_H=1
        HAVE_SMMINTRIN_H=1
        HAVE_AVXINTRIN_H=1
        HAVE_AVX2INTRIN_H=1
        HAVE_AVX512FINTRIN_H=1
        HAVE_WMMINTRIN_H=1
        HAVE_RDRAND=1
    )

    # runtime.c needs XGETBV to verify that Windows has enabled AVX state
    # saving. Restrict this macro to that file so it does not enable the
    # optional assembly implementations elsewhere in libsodium.
    set_source_files_properties(
        "${CMAKE_CURRENT_SOURCE_DIR}/src/sodium/runtime.c"
        PROPERTIES COMPILE_DEFINITIONS "HAVE_AVX_ASM=1"
    )
endif()

if(MSVC)
    target_compile_options(libsodium PRIVATE /W0)
else()
    target_compile_options(libsodium PRIVATE
        -fvisibility=hidden
        -fno-strict-aliasing
        -fno-strict-overflow
        -fwrapv
        -Wno-unused-function
        -Wno-unused-parameter
    )
endif()

set_target_properties(libsodium PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
    POSITION_INDEPENDENT_CODE ON
)
